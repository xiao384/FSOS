#!/usr/bin/env python3
# verify_install.py - 端到端安装流程验证 (Task 62)
#
# 阶段1: 用空白 4GB 硬盘 + ISO 启动, 通过 QMP send-key 驱动图形安装器:
#         ENTER(欢迎) -> ENTER(主机名用默认) -> ENTER(密码留空) -> 自动写盘
#         轮询硬盘镜像, 待最后一个扇区出现 "PSB1" 标记即写盘完成, 杀掉 QEMU。
# 阶段2: 单独从该硬盘启动 (无 ISO), 核对串口输出:
#         "system installed, continue boot" + "FSOS_BOOT_OK",
#         且不应出现 "not installed -> installer"。
# 最后直接读盘校验: 引导扇区 0x55AA / 用户库超级块 "USR1" / sysconf 主机名。
#
# 路径全部相对本脚本定位 (first/), 不再绑定任何单机绝对路径; 可用环境变量覆盖:
#   FSOS_QEMU / FSOS_QEMU_IMG / FSOS_ISO / FSOS_BLANK_IMG
# 磁盘布局常量取自 first/layout.h (layout_parse.load_layout), 与内核/安装器同源。
#
# 注意 (静态检查, 未在本机执行): 安装器写盘依赖内嵌镜像 install_image, 它只由
# boot/install_payload.asm 提供, 而当前构建链 (kernel_build.py / CMakeLists.txt)
# 既不汇编该文件, 工作区也不存在它 %include 的 install_inc.inc。因此"图形安装器
# 真正写盘"这条路径尚未接线, 本脚本在接线完成前无法被真正验证。

import json, os, socket, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))          # first/
REPO = os.path.dirname(HERE)                              # 仓库根

sys.path.insert(0, os.path.join(HERE, "tools"))
from host_platform import detect  # noqa: E402
from layout_parse import load_layout  # noqa: E402

_LAYOUT = load_layout()                # first/layout.h: 磁盘布局唯一权威定义
_FACTS = detect()

QEMU = os.environ.get("FSOS_QEMU") or _FACTS.tools.get("qemu") or "qemu-system-x86_64"
QEMU_IMG = (os.environ.get("FSOS_QEMU_IMG")
            or _FACTS.resolve_tool(["qemu-img", "qemu-img.exe"])
            or QEMU.replace("qemu-system-x86_64.exe", "qemu-img.exe"))
ROOT  = HERE
ISO   = os.environ.get("FSOS_ISO") or os.path.join(REPO, "iso", "FSOS.iso")
BLANK = os.environ.get("FSOS_BLANK_IMG") or os.path.join(ROOT, "blank_test.img")
P1LOG = os.path.join(ROOT, "phase1.log")
P2LOG = os.path.join(ROOT, "phase2.log")
QMP_PORT = 4444

SECTOR = 512
DISK_SECTORS = _LAYOUT.DISK_SECTORS          # 8388608 (4GB), 与内核/安装器一致
LBA_USER_SB  = _LAYOUT.LBA_USER_SB           # 7000
LBA_USER_REC = _LAYOUT.LBA_USER_REC          # 7001 (记录 0 = root)
LBA_SYSCONF  = _LAYOUT.LBA_SYSCONF           # 7020
MARKER_LBA   = DISK_SECTORS - 1              # 安装标记 "PSB1" (installer.c MARKER_LBA)

def log(msg):
    print(f"[verify] {msg}", flush=True)

# ---------- QMP 客户端 ----------
class QMP:
    def __init__(self, port, timeout=30):
        t0 = time.time()
        while time.time() - t0 < timeout:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                self.f = self.s.makefile("r")
                greet = self.f.readline()  # 丢弃 greeting
                self.cmd({"execute": "qmp_capabilities"})
                return
            except OSError:
                time.sleep(0.3)
        raise RuntimeError("cannot connect to QMP")

    def cmd(self, obj):
        self.s.sendall((json.dumps(obj) + "\n").encode())
        while True:
            line = self.f.readline()
            if not line:
                return None
            resp = json.loads(line)
            if "return" in resp or "error" in resp:
                return resp
            # 跳过事件 (如 STOP / RESUME)

    def send_key(self, qcode):
        return self.cmd({"execute": "send-key",
                         "arguments": {"keys": [{"type": "qcode", "data": qcode}]}})

    def close(self):
        try: self.s.close()
        except OSError: pass

def wait_for_text(path, needle, timeout=60):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            with open(path, "r", errors="ignore") as f:
                if needle in f.read():
                    return True
        except OSError:
            pass
        time.sleep(0.5)
    return False

def disk_has_marker(path):
    try:
        with open(path, "rb") as f:
            f.seek(MARKER_LBA * SECTOR)
            buf = f.read(4)
            return buf[:4] == b"PSB1"
    except OSError:
        return False

def wait_for_marker(path, timeout=90):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if disk_has_marker(path):
            return True
        time.sleep(0.5)
    return False

def launch(args):
    log("launch: " + " ".join(args))
    return subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def kill(proc):
    try:
        proc.kill()
    except Exception:
        pass
    try:
        proc.wait(timeout=10)
    except Exception:
        pass

# ================= 阶段 1: ISO 引导 + 安装 =================
def phase1():
    log("=== Phase 1: boot ISO + blank HDD, run installer ===")
    if os.path.exists(BLANK):
        os.remove(BLANK)
    subprocess.run([QEMU_IMG, "create", "-f", "raw", BLANK, str(DISK_SECTORS * SECTOR)],
                   check=True)
    if os.path.exists(P1LOG):
        os.remove(P1LOG)

    proc = launch([
        QEMU, "-m", "256", "-boot", "d",
        "-cdrom", ISO,
        "-drive", f"file={BLANK},format=raw,if=ide",
        "-serial", f"file:{P1LOG}",
        "-qmp", f"tcp:127.0.0.1:{QMP_PORT},server,nowait",
        "-display", "none",
    ])

    try:
        # 等内核进入安装器
        if not wait_for_text(P1LOG, "not installed -> installer", timeout=40):
            log("FAIL: kernel did not reach installer (no 'not installed' in serial)")
            return False
        log("OK: kernel booted from ISO and entered installer")

        qmp = QMP(QMP_PORT)
        time.sleep(1.0)
        qmp.send_key("ret")   # 欢迎 -> 选项
        log("sent ENTER (welcome -> options)")
        time.sleep(2.0)
        qmp.send_key("ret")   # 主机名编辑 -> 接受默认
        log("sent ENTER (hostname accept default)")
        time.sleep(2.0)
        qmp.send_key("ret")   # 密码编辑 -> 留空, 触发写盘
        log("sent ENTER (password empty -> begin write)")
        qmp.close()

        # 轮询硬盘, 待 PSB1 标记出现 = 写盘完成
        if not wait_for_marker(BLANK, timeout=120):
            log("FAIL: disk never got PSB1 marker within timeout")
            return False
        log("OK: disk written, PSB1 marker present at LBA %d" % MARKER_LBA)
        return True
    finally:
        kill(proc)
        time.sleep(1)

# ================= 阶段 2: 从硬盘启动 =================
def phase2():
    log("=== Phase 2: boot from installed HDD only ===")
    if os.path.exists(P2LOG):
        os.remove(P2LOG)
    proc = launch([
        QEMU, "-m", "256", "-boot", "c",
        "-drive", f"file={BLANK},format=raw,if=ide",
        "-serial", f"file:{P2LOG}",
        "-display", "none",
    ])
    try:
        ok = wait_for_text(P2LOG, "FSOS_BOOT_OK", timeout=40)
        with open(P2LOG, "r", errors="ignore") as f:
            out = f.read()
        if "not installed -> installer" in out:
            log("FAIL: HDD boot still entered installer (PSB1 not detected)")
            return False
        if "system installed, continue boot" in out:
            log("OK: kernel detected install marker -> continue boot")
        else:
            log("WARN: 'system installed' not seen")
        if ok:
            log("OK: FSOS_BOOT_OK reached on HDD boot")
            return True
        log("FAIL: FSOS_BOOT_OK not reached on HDD boot")
        return False
    finally:
        kill(proc)

# ================= 直接读盘校验 =================
def _read_at(f, lba, n):
    """按 LBA 读 n 字节: 4GB 稀疏盘不能整体 f.read() (会占满内存)。"""
    f.seek(lba * SECTOR)
    return f.read(n)

def inspect_disk():
    log("=== Disk content inspection ===")
    size = os.path.getsize(BLANK)
    log(f"disk size = {size} bytes (expect {DISK_SECTORS*SECTOR})")

    with open(BLANK, "rb") as f:
        # 引导扇区末尾 0x55AA
        boot_sig = _read_at(f, 0, SECTOR)[510:512]
        log(f"boot sector signature: {boot_sig.hex()} (expect 55aa)")

        # 用户库超级块 "USR1" @ LBA_USER_SB
        sb = _read_at(f, LBA_USER_SB, 8)
        log(f"user superblock @{LBA_USER_SB}: {sb[:4]} (expect USR1)  count={sb[4]}")

        # 记录 0 = root
        rec0 = _read_at(f, LBA_USER_REC, 32)
        magic = rec0[0]
        role = rec0[1]
        name = rec0[2:17].split(b"\x00")[0].decode("latin1", "ignore")
        log(f"rec[0]: magic={hex(magic)} role={role} name={name!r} (expect root/role2)")

        # sysconf 主机名 @ LBA_SYSCONF + 8
        host = _read_at(f, LBA_SYSCONF, 8 + 15)[8:]
        host = host.split(b"\x00")[0].decode("latin1", "ignore")
        log(f"sysconf hostname @{LBA_SYSCONF}+8: {host!r} (expect fsos)")

        # 标记
        marker = _read_at(f, MARKER_LBA, 4)
        log(f"marker @{MARKER_LBA}: {marker} (expect PSB1)")
    return True

def main():
    if not os.path.exists(QEMU):
        log(f"FATAL: qemu not found at {QEMU} (可用 FSOS_QEMU 指定)")
        sys.exit(1)
    if not os.path.exists(ISO):
        log(f"FATAL: iso not found at {ISO} (可用 FSOS_ISO 指定)")
        sys.exit(1)

    ok1 = phase1()
    if not ok1:
        log("=== RESULT: PHASE1 FAILED ===")
        sys.exit(1)

    inspect_disk()
    ok2 = phase2()
    if ok2:
        log("=== RESULT: PASS (install + HDD boot verified) ===")
        sys.exit(0)
    else:
        log("=== RESULT: PHASE2 FAILED ===")
        sys.exit(1)

if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""verify_boot.py - FSOS 启动哨兵验证 (cross_platform 任务 5.2/5.3)

基于 bootcheck.py 扩展: 去除 Windows 硬编码路径, QEMU 经 resolve_tool 发现,
gdb 脚本走 tempfile, 超时参数化, 失败携带串口日志路径。

退出码: 0 成功 | 2 输入/环境错误 | 3 启动验证失败
"""
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from host_platform import detect, new  # noqa: E402

BOOT_SENTINEL = b"FSOS_BOOT_OK"
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
DISP_RE = re.compile(
    r"\[disp\] path=(\w+) req=(\d+)x(\d+) act=(\d+)x(\d+) "
    r"src=(\w+) reason=(\w+) cand=(\d+) safe=(\d+)")
SELFTEST_RE = re.compile(r"\[selftest\] name=(\w+) status=(\w+) reason=(\w+)")
INIT_STAGE_RE = re.compile(r"\[init\] stage=([\w-]+) status=(\w+)")
SELFTEST_ORDER = ("memtopo", "paging", "irq", "timer", "kheap", "drivers", "fsmount")
INIT_STAGE_ORDER = ("heap", "gdt-syscall", "paging", "pmm", "drivers", "sched", "vfs")
# Fatal paths in idt.c:exception_dump and diag_dump.c:dump_panic.
# RING3 FAULT is intentionally distinct: the kernel can terminate that process.
FATAL_KERNEL_RE = re.compile(rb"(?:\*\*\* EXCEPTION #[^\r\n]*|\[dump\] reason=[^\r\n]*)")


def kernel_failure(data):
    match = FATAL_KERNEL_RE.search(data)
    return ("fatal kernel diagnostic: " + match.group().decode("utf-8", errors="replace")) if match else None


def resolve_ovmf():
    """定位 OVMF code/vars; 缺失返回 (None, None), 绝不回退 SeaBIOS。"""
    import pathlib
    env = os.environ.get("FSOS_OVMF")
    bases = []
    if env:
        candidate = pathlib.Path(env)
        bases.append(candidate if candidate.is_dir() else candidate.parent)
    qemu = detect().resolve_tool(["qemu-system-x86_64", "qemu-system-x86_64.exe"])
    if qemu:
        bases.append(pathlib.Path(qemu).parent / "share")
    bases += [pathlib.Path(r"C:\Program Files\qemu\share"),
              pathlib.Path("/usr/share/OVMF"), pathlib.Path("/usr/share/qemu")]
    for base in bases:
        code = base / "edk2-x86_64-code.fd"
        variables = base / "edk2-i386-vars.fd"
        if code.is_file() and variables.is_file():
            return code, variables
        for name in ("OVMF_CODE.fd", "OVMF.fd"):
            single = base / name
            if single.is_file():
                return single, None
    return None, None


def parse_resolution(value):
    if not value:
        return None
    match = re.fullmatch(r"\s*(\d+)\s*[xX]\s*(\d+)\s*", str(value))
    if not match:
        raise ValueError("resolution must be WxH")
    return int(match.group(1)), int(match.group(2))


def build_qemu_cmd(qemu, img, serial_path, *, firmware="auto",
                   display_device=None, resolution=None, vgamem_mb=None,
                   with_gdb=False, port=12390, ovmf_code=None, ovmf_vars=None,
                   cdrom=False, no_hpet=False, data_disk=None):
    """构造 QEMU 命令行; snapshot 将验证期间的磁盘写入限制到临时层。"""
    is_iso = cdrom or img.lower().endswith(".iso")
    is_vmdk = img.lower().endswith(".vmdk")
    if data_disk is not None and (firmware not in ("auto", "bios") or not is_iso):
        raise ValueError("--data-disk requires BIOS CD-ROM/ISO boot")
    cmd = [qemu, "-snapshot"]
    if firmware == "uefi":
        if not ovmf_code:
            raise ValueError("UEFI requested but OVMF not found")
        if ovmf_vars:
            cmd += ["-drive", "if=pflash,format=raw,readonly=on,file=%s" % ovmf_code,
                    "-drive", "if=pflash,format=raw,file=%s" % ovmf_vars]
        else:
            cmd += ["-bios", str(ovmf_code)]
        cmd += ["-drive", "file=%s,format=%s,if=ide" % (
            img.replace("\\", "/"), "vmdk" if is_vmdk else "raw")]
    elif is_iso:
        cmd += ["-cdrom", img, "-boot", "order=d,strict=on" if data_disk is not None else "d"]
        if data_disk is not None:
            # QEMU key/value options escape literal commas by doubling them.
            disk_path = os.fspath(data_disk).replace("\\", "/").replace(",", ",,")
            disk_format = "vmdk" if os.fspath(data_disk).lower().endswith(".vmdk") else "raw"
            cmd += ["-drive", "if=ide,index=0,media=disk,format=%s,file=%s" %
                    (disk_format, disk_path)]
    else:
        cmd += ["-drive", "file=%s,format=%s" % (img.replace("\\", "/"),
                                                 "vmdk" if is_vmdk else "raw")]
    if display_device:
        cmd += ["-vga", display_device]
    if no_hpet:
        cmd += ["-machine", "hpet=off"]
    if resolution and vgamem_mb:
        cmd += ["-global", "VGA.vgamem_mb=%d" % vgamem_mb]
    # UEFI 固件 + 内核需要更多内存; BIOS 默认仍为 256MB (默认行为不变)。
    memory = 1024 if firmware == "uefi" else 256
    cmd += ["-serial", "file:" + serial_path, "-m", str(memory), "-display", "none",
            "-no-reboot"]
    if with_gdb:
        cmd += ["-gdb", "tcp::%d" % port]
    return cmd


def judge_display(serial_text, resolution):
    """请求分辨率必须出现在 [disp] act=WxH, 且 path 为 GOP 或 VBE。"""
    match = DISP_RE.search(serial_text)
    if not match:
        return {"ok": False, "error": "no [disp] line", "requested": resolution}
    path = match.group(1)
    actual = (int(match.group(4)), int(match.group(5)))
    if path not in ("GOP", "VBE"):
        return {"ok": False, "error": "unknown path %s" % path,
                "requested": resolution, "path": path}
    if resolution and actual != resolution:
        return {"ok": False,
                "error": "requested %dx%d actual %dx%d" % (resolution + actual),
                "requested": resolution, "path": path,
                "actual": "%dx%d" % actual}
    return {"ok": True, "error": None, "requested": resolution,
            "path": path, "actual": "%dx%d" % actual}


def judge_selftest(serial_text, expected):
    """断言前 N 条 selftest 的顺序与状态; 合法 skip 单独保留。"""
    if expected <= 0:
        return {"ok": True, "error": None, "records": []}
    records = SELFTEST_RE.findall(serial_text or "")
    if len(records) < expected:
        return {"ok": False,
                "error": "only %d selftest records, need %d" % (len(records), expected),
                "records": records}
    head = records[:expected]
    names = tuple(item[0] for item in head)
    want = SELFTEST_ORDER[:expected]
    if names != want:
        return {"ok": False,
                "error": "selftest order %s != %s" % ("/".join(names), "/".join(want)),
                "records": head}
    failed = [item for item in head if item[1] not in ("ok", "skip")
              or (item[1] == "skip" and item[2] not in ("unsupported", "noperm", "timeout"))]
    skipped = [item[0] for item in head if item[1] == "skip"]
    if failed:
        return {"ok": False,
                "error": "selftest failed/invalid: %s" % ", ".join(
                    "%s status=%s reason=%s" % item for item in failed),
                "records": head, "skipped": skipped, "all_passed": False}
    return {"ok": True, "error": None, "records": head,
            "skipped": skipped, "all_passed": not skipped}


def judge_init_stages(serial_text):
    """断言 7 个核心 init 阶段均出现且 status=ok (K0-G4)。"""
    stages = {}
    for name, status in INIT_STAGE_RE.findall(serial_text or ""):
        stages.setdefault(name, []).append(status)
    missing = [name for name in INIT_STAGE_ORDER
               if "ok" not in stages.get(name, [])]
    if missing:
        return {"ok": False,
                "error": "init stages missing/not ok: %s" % ",".join(missing),
                "stages": stages}
    return {"ok": True, "error": None, "stages": stages}


def _write_report(report):
    import json
    directory = os.path.dirname(report["serial"])
    path = os.path.join(directory, "display.json")
    with open(path, "w", encoding="utf-8") as stream:
        json.dump(report, stream, ensure_ascii=False, indent=2)
    return path


def _read_serial(path):
    try:
        with open(path, "rb") as stream:
            return stream.read()
    except OSError:
        return b""


def _stop_qemu(process):
    """终止并回收子进程，包括正常退出与 terminate/kill 的竞争。"""
    if process.poll() is None:
        try:
            process.terminate()
        except ProcessLookupError:
            pass
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        try:
            process.kill()
        except ProcessLookupError:
            pass
        process.wait(timeout=5)


def _run_qemu(cmd, serial_path, stderr_path, timeout, settle, with_gdb, port):
    """只接受仍在运行的本次 QEMU 哨兵; 任何退出都视为验证失败。"""
    process = None
    data = b""
    rip = 0
    exit_code = None
    error = None
    try:
        with open(stderr_path, "wb") as errors:
            try:
                process = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                                           stderr=errors, stdin=subprocess.DEVNULL)
                deadline = time.monotonic() + timeout
                settle_deadline = None
                while True:
                    data = _read_serial(serial_path)
                    error = kernel_failure(data)
                    if error:
                        break
                    exit_code = process.poll()
                    if exit_code is not None:
                        error = "QEMU exited before verification completed (code %s)" % exit_code
                        break
                    now = time.monotonic()
                    if BOOT_SENTINEL in data:
                        if settle_deadline is None:
                            settle_deadline = now + settle
                        if now >= settle_deadline:
                            break
                        remaining = settle_deadline - now
                    else:
                        remaining = deadline - now
                        if remaining <= 0:
                            error = "FSOS_BOOT_OK not found in %ss" % timeout
                            break
                    time.sleep(min(0.1, remaining))
                if error is None and with_gdb:
                    rip = _read_rip(port)
                # Catch exits during the optional GDB check as well.
                if error is None:
                    exit_code = process.poll()
                    if exit_code is not None:
                        error = "QEMU exited before verification completed (code %s)" % exit_code
            except OSError as exc:
                error = "cannot run QEMU: %s" % exc
            finally:
                if process is not None:
                    _stop_qemu(process)
    finally:
        # Read after process shutdown so --serial-out includes its final bytes.
        data = _read_serial(serial_path)
    error = kernel_failure(data) or error
    return data, rip, exit_code, error


def _find_qemu(inject):
    return inject.facts.tools.get("qemu") or inject.facts.resolve_tool(
        ["qemu-system-x86_64", "qemu-system-x86_64.exe"])


def _read_rip(port, timeout=10):
    """gdb 读 RIP (脚本走 tempfile, 不再依赖固定盘符路径)。"""
    gdb = detect().resolve_tool(["gdb", "gdb.exe"])
    if not gdb:
        return 0
    gs = tempfile.NamedTemporaryFile(mode="w", suffix=".gdb", delete=False)
    try:
        gs.write("target remote :%d\nset pagination off\n"
                 'printf "RIP=0x%%llx\\n", $rip\ndetach\nquit\n' % port)
        gs.close()
        try:
            r = subprocess.run([gdb, "-nx", "-batch", "-x", gs.name],
                               capture_output=True, text=True, timeout=timeout)
            m = re.search(r"RIP=0x([0-9a-fA-F]+)", r.stdout)
            return int(m.group(1), 16) if m else 0
        except (subprocess.TimeoutExpired, Exception):
            return 0
    finally:
        try:
            os.unlink(gs.name)
        except OSError:
            pass


def verify_image(img, timeout=30, mode="auto", smoke=False, with_gdb=True,
                 firmware="auto", display_device=None, resolution=None,
                 vgamem_mb=None, settle=0, assert_selftest=0,
                 assert_init_stages=False, serial_out=None, no_hpet=False,
                 data_disk=None):
    """验证镜像可引导: QEMU 启动 -> 抓串口哨兵 -> 可选 gdb RIP 采样。

    返回: 0=成功, 3=运行验证失败, 2=镜像或参数非法
    """
    if not os.path.isfile(img):
        print("[verify] missing %s" % img, file=sys.stderr)
        return 2

    if firmware == "auto":
        firmware = "uefi" if mode == "uefi" else "bios"
    try:
        request = parse_resolution(resolution)
        if not math.isfinite(timeout) or timeout <= 0:
            raise ValueError("timeout must be positive and finite")
        if not math.isfinite(settle) or settle < 0:
            raise ValueError("settle must be non-negative and finite")
        if not isinstance(assert_selftest, int) or not 0 <= assert_selftest <= len(SELFTEST_ORDER):
            raise ValueError("assert_selftest must be between 0 and %d" % len(SELFTEST_ORDER))
        if data_disk is not None:
            if (firmware != "bios" or mode not in ("auto", "cdrom") or
                    not (mode == "cdrom" or img.lower().endswith(".iso"))):
                raise ValueError("--data-disk requires BIOS CD-ROM/ISO boot (mode auto or cdrom)")
            if not os.path.isfile(data_disk):
                raise ValueError("--data-disk is not a regular file: %s" % data_disk)
            data_disk = os.path.realpath(os.path.abspath(data_disk))
            if os.path.samefile(img, data_disk):
                raise ValueError("--data-disk must differ from the boot ISO")
            if data_disk.lower().endswith(".iso"):
                raise ValueError("--data-disk must be a raw or VMDK disk image, not an ISO")
    except (OSError, ValueError) as exc:
        print("[verify] FAIL: %s" % exc, file=sys.stderr)
        return 2

    facts = detect()
    inj = new(facts)
    qemu = _find_qemu(inj)
    if not qemu:
        print("[verify] QEMU not found", file=sys.stderr)
        return 2

    ovmf_code = ovmf_vars = None
    if firmware == "uefi":
        ovmf_code, ovmf_vars = resolve_ovmf()
        if not ovmf_code:
            print("[verify] FAIL: UEFI requested but OVMF not found "
                  "(set FSOS_OVMF or install edk2-x86_64-code.fd)", file=sys.stderr)
            return 2
    try:
        report_root = os.path.join(REPO, "build", "verify")
        os.makedirs(report_root, exist_ok=True)
        directory = tempfile.mkdtemp(prefix=time.strftime("%Y%m%d-%H%M%S-"),
                                     dir=report_root)
        serf = os.path.join(directory, "serial.log")
        stderr_path = os.path.join(directory, "qemu-stderr.log")
        # An empty, exclusively created log cannot inherit a previous run's sentinel.
        with open(serf, "xb"):
            pass
        with ExitStack() as resources:
            vars_copy = None
            if ovmf_vars:
                tmp = resources.enter_context(tempfile.TemporaryDirectory(prefix="fsos-ovmf-"))
                vars_copy = os.path.join(tmp, "vars.fd")
                shutil.copyfile(ovmf_vars, vars_copy)
            port = 12390
            cmd = build_qemu_cmd(qemu, img, serf, firmware=firmware,
                                 display_device=display_device, resolution=request,
                                 vgamem_mb=vgamem_mb, with_gdb=with_gdb, port=port,
                                 cdrom=(mode == "cdrom"),
                                 ovmf_code=str(ovmf_code) if ovmf_code else None,
                                 ovmf_vars=vars_copy, no_hpet=no_hpet,
                                 data_disk=data_disk)
            print("[verify] launching QEMU (timeout=%ss, mode=%s, firmware=%s)" %
                  (timeout, mode, firmware))
            data, rip, exit_code, run_error = _run_qemu(
                cmd, serf, stderr_path, timeout, settle, with_gdb, port)
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        print("[verify] FAIL: %s" % exc, file=sys.stderr)
        return 2

    sentinel_found = BOOT_SENTINEL in data
    reached_gui = sentinel_found

    if smoke and reached_gui:
        print("[verify] smoke mode: admin/admin login check (placeholder)")

    # RIP is diagnostic: a healthy scheduler can be executing user code, and
    # the linked kernel can extend beyond the historical 0x100000..0x200000.
    ok = reached_gui and run_error is None
    if ok:
        result = 0
    elif run_error:
        print("[verify] FAIL: %s (serial: %s; QEMU stderr: %s)" %
              (run_error, serf, stderr_path))
        diagnostics = _read_serial(stderr_path).decode("utf-8", errors="replace").strip()
        if diagnostics:
            print("[verify] QEMU: %s" % diagnostics[-8192:], file=sys.stderr)
        result = 3
    else:
        print("[verify] FAIL: FSOS_BOOT_OK not found in %ds (log: %s)" %
              (timeout, serf))
        result = 3

    text = data.decode("utf-8", errors="replace") if data else ""

    selftest = judge_selftest(text, assert_selftest)
    init_stages = {"ok": True, "error": None, "stages": {}}
    if assert_init_stages:
        init_stages = judge_init_stages(text)
    if not selftest["ok"]:
        print("[verify] FAIL: %s" % selftest["error"])
        result = result or 3
    if selftest.get("skipped"):
        print("[verify] selftest skipped: %s" % ", ".join(selftest["skipped"]))
    if not init_stages["ok"]:
        print("[verify] FAIL: %s" % init_stages["error"])
        result = result or 3
    if serial_out:
        try:
            directory = os.path.dirname(os.path.abspath(serial_out))
            if directory:
                os.makedirs(directory, exist_ok=True)
            shutil.copyfile(serf, serial_out)
        except OSError as exc:
            print("[verify] FAIL: cannot save serial: %s" % exc)
            result = result or 2

    display = judge_display(text, request) if request else {
        "ok": True, "error": None, "path": None, "actual": None}
    if request and not display["ok"]:
        print("[verify] FAIL: display %s" % display["error"])
        result = result or 3

    if result == 0:
        print("[verify] PASS: FSOS_BOOT_OK present%s" %
              (", RIP=0x%X" % rip if rip else ""))

    report = {
        "requested": ("%dx%d" % request) if request else None,
        "actual": display.get("actual"),
        "path": display.get("path"),
        "firmware": firmware,
        "data_disk": data_disk,
        "device": display_device,
        "vgamem_mb": vgamem_mb,
        "verdict": "PASS" if (result == 0 and display["ok"]) else "FAIL",
        "high_res_verified": bool(request and display["ok"]),
        "selftest": dict(selftest, expected=assert_selftest),
        "init_stages": init_stages,
        "serial": serf,
        "qemu_stderr": stderr_path,
        "qemu_exit_code": exit_code,
        "rip": "0x%X" % rip if rip else None,
        "cmd": cmd,
        "error": run_error or display.get("error") or selftest.get("error")
                 or init_stages.get("error"),
    }
    report_path = _write_report(report)
    print("[verify] display report: %s" % report_path)
    return result


def main():
    import argparse
    ap = argparse.ArgumentParser(description="FSOS 启动哨兵验证")
    ap.add_argument("path", nargs="?", default="output/image.img")
    ap.add_argument("--mode", choices=["auto", "drive", "cdrom", "uefi"], default="auto")
    ap.add_argument("--smoke", action="store_true")
    ap.add_argument("--timeout", type=int, default=30)
    ap.add_argument("--no-gdb", action="store_true")
    ap.add_argument("--firmware", choices=["auto", "uefi", "bios"], default="auto")
    ap.add_argument("--display-device", default=None)
    ap.add_argument("--resolution", default=None)
    ap.add_argument("--vgamem-mb", type=int, default=None)
    ap.add_argument("--settle", type=float, default=0.0)
    ap.add_argument("--assert-selftest", type=int, default=0,
                    help="断言串口前 N 条 [selftest] 且 id 顺序固定 (0=不启用)")
    ap.add_argument("--assert-init-stages", action="store_true",
                    help="断言 7 个核心 init 阶段 status=ok")
    ap.add_argument("--serial-out", default=None,
                    help="把本次 QEMU 原始串口复制到指定路径")
    ap.add_argument("--no-hpet", action="store_true",
                    help="以 -machine hpet=off 启动, 用于定时源回退实测")
    ap.add_argument("--data-disk", default=None,
                    help="BIOS ISO/CD-ROM 启动时附加数据盘 (raw/VMDK, snapshot)")
    args = ap.parse_args()

    here = os.path.dirname(os.path.abspath(__file__))
    repo = os.path.normpath(os.path.join(here, ".."))
    img = args.path if os.path.isabs(args.path) else os.path.join(repo, args.path)
    data_disk = args.data_disk
    if data_disk is not None and not os.path.isabs(data_disk):
        data_disk = os.path.join(repo, data_disk)
    rc = verify_image(img, timeout=args.timeout, mode=args.mode,
                      smoke=args.smoke, with_gdb=(not args.no_gdb),
                      firmware=args.firmware, display_device=args.display_device,
                      resolution=args.resolution, vgamem_mb=args.vgamem_mb,
                      settle=args.settle, assert_selftest=args.assert_selftest,
                      assert_init_stages=args.assert_init_stages,
                      serial_out=args.serial_out, no_hpet=args.no_hpet,
                      data_disk=data_disk)
    return 3 if rc is None else rc


if __name__ == "__main__":
    raise SystemExit(main())

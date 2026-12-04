#!/usr/bin/env python3
"""ui_test.py - 用 QEMU(QMP) 驱动 FSOS 进行 UI 截图/交互测试。

用法:
  python ui_test.py boot [--img output/image.img] [--out output/ui_shots/01_desktop.png]
      启动 QEMU(无头/VNC), 等待引导, 截桌面图, 打印分辨率
  python ui_test.py shot  --out <png>        连接已运行 QEMU 截一帧
  python ui_test.py key   --q <qcode>        发一个键 (如 ret, spc, a, backspace, meta)
  python ui_test.py type  --s "hello"        发一串字符
  python ui_test.py click --x 100 --y 500 [--btn left]   绝对坐标点击
  python ui_test.py move  --x 100 --y 500    移动鼠标
  python ui_test.py wait  --ms 800           等待
  python ui_test.py kill                      结束 QEMU
"""
import os, sys, json, socket, time, subprocess, struct, argparse

QEMU = r"C:\Program Files\qemu\qemu-system-x86_64.exe"
QMP_HOST = "127.0.0.1"
QMP_PORT = 4444
VNC_DISPLAY = 1
VNC_PORT = 5900 + VNC_DISPLAY


# ---------- VNC 输入 (QEMU 将绝对坐标换算为 PS/2 相对移动驱动客户机) ----------
KEYSYM = {
    "ret": 0xFF0D, "enter": 0xFF0D, "backspace": 0xFF08, "esc": 0xFF1B,
    "tab": 0xFF09, "spc": 0x20, "space": 0x20, "win": 0xFFEB, "super": 0xFFEB,
    "up": 0xFF52, "down": 0xFF54, "left": 0xFF51, "right": 0xFF53,
}


class VNC:
    """最小 RFB 客户端: 握手 + PointerEvent/KeyEvent, 不读帧缓冲。"""

    def __init__(self, port=VNC_PORT, timeout=10):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        self.s.settimeout(timeout)
        ver = self._recvn(12)
        self.s.sendall(b"RFB 003.008\n")
        n = self._recvn(1)[0]
        sec = self._recvn(n) if n else b""
        if 1 not in sec:
            raise RuntimeError("no None security: %s" % list(sec))
        self.s.sendall(b"\x01")
        if ver >= b"RFB 003.007":
            if self._recvn(4) != b"\x00\x00\x00\x00":
                raise RuntimeError("security failed")
        self.s.sendall(b"\x01")                    # ClientInit: shared
        si = self._recvn(24)
        self.width, self.height = struct.unpack(">HH", si[:4])
        name_len = struct.unpack(">I", si[20:24])[0]          # name 长度在 24 字节内
        self._recvn(name_len)
        self.s.sendall(struct.pack(">BxH", 2, 1) + struct.pack(">i", 0))
        self.buttons = 0

    def _recvn(self, n):
        buf = b""
        while len(buf) < n:
            c = self.s.recv(n - len(buf))
            if not c:
                raise RuntimeError("VNC closed")
            buf += c
        return buf

    def pointer(self, x, y, buttons):
        self.s.sendall(struct.pack(">BBHH", 5, buttons, int(x), int(y)))

    def key(self, keysym, down):
        self.s.sendall(struct.pack(">BBxxI", 4, 1 if down else 0, keysym))

    def tap(self, keysym):
        self.key(keysym, True); time.sleep(0.03)
        self.key(keysym, False); time.sleep(0.03)

    def move(self, x, y):
        self.pointer(x, y, 0); time.sleep(0.05)

    def click(self, x, y, button="left"):
        mask = 1 if button == "left" else 4
        self.pointer(x, y, 0); time.sleep(0.05)
        self.pointer(x, y, mask); time.sleep(0.06)
        self.pointer(x, y, 0); time.sleep(0.06)

    def drag(self, x0, y0, x1, y1, steps=12):
        self.pointer(x0, y0, 0); time.sleep(0.05)
        self.pointer(x0, y0, 1); time.sleep(0.06)
        for i in range(1, steps + 1):
            self.pointer(x0 + (x1 - x0) * i // steps,
                         y0 + (y1 - y0) * i // steps, 1)
            time.sleep(0.02)
        self.pointer(x1, y1, 0); time.sleep(0.06)

    def close(self):
        try:
            self.s.close()
        except Exception:
            pass


def get_vnc():
    return VNC()


def qemu_img_path():
    here = os.path.dirname(os.path.abspath(__file__))
    repo = os.path.normpath(os.path.join(here, ".."))
    return os.path.join(repo, "output", "image.img")


class QMP:
    def __init__(self, host, port, timeout=10):
        self.s = socket.create_connection((host, port), timeout=timeout)
        self.f = self.s.makefile("rwb")
        line = self.f.readline()
        if b"QMP" not in line:
            raise RuntimeError("no QMP greeting: %r" % line)
        self._send({"execute": "qmp_capabilities"})
        self._read_return()

    def _send(self, obj):
        self.f.write((json.dumps(obj) + "\r\n").encode())
        self.f.flush()

    def _read_msg(self):
        while True:
            line = self.f.readline()
            if not line:
                return None
            line = line.strip()
            if not line:
                continue
            msg = json.loads(line)
            if "event" in msg:
                continue
            return msg

    def _read_return(self):
        msg = self._read_msg()
        if msg is None:
            raise RuntimeError("QMP closed")
        if "error" in msg:
            raise RuntimeError("QMP error: %s" % msg["error"])
        return msg.get("return")

    def cmd(self, exe, args=None):
        self._send({"execute": exe, "arguments": args or {}})
        return self._read_return()

    def screendump(self, path):
        self.cmd("screendump", {"filename": path.replace("\\", "/")})

    def send_key(self, qcode):
        self.cmd("send-key", {"keys": [{"type": "qcode", "data": qcode}]})

    def mouse_move(self, x, y):
        self.cmd("input-send-event", {"events": [
            {"type": "abs", "data": {"axis": "x", "value": int(x)}},
            {"type": "abs", "data": {"axis": "y", "value": int(y)}},
        ]})

    def mouse_button(self, button, down):
        self.cmd("input-send-event", {"events": [
            {"type": "btn", "data": {"down": bool(down), "button": button}}]})

    def click(self, x, y, button="left"):
        self.mouse_move(x, y)
        time.sleep(0.05)
        self.mouse_button(button, True)
        time.sleep(0.05)
        self.mouse_button(button, False)
        time.sleep(0.08)

    def close(self):
        try:
            self.s.close()
        except Exception:
            pass


def wait_qmp(timeout=30):
    t = time.time() + timeout
    while time.time() < t:
        try:
            q = QMP(QMP_HOST, QMP_PORT, timeout=2)
            return q
        except Exception:
            time.sleep(0.5)
    return None


def launch(img):
    cmd = [QEMU, "-m", "512", "-drive", "file=%s,format=raw" % img,
           "-vnc", ":%d" % VNC_DISPLAY,
           "-serial", "file:output/serial_ui.log",
           "-qmp", "tcp:%s:%d,server,nowait" % (QMP_HOST, QMP_PORT),
           "-no-reboot", "-boot", "c"]
    subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     creationflags=0x00000008)  # DETACHED_PROCESS


def convert_ppm_png(ppm, png):
    try:
        from PIL import Image
        im = Image.open(ppm)
        im.save(png)
        return im.size
    except Exception as e:
        print("[ui_test] convert failed: %s" % e)
        return None


def boot(args):
    img = args.img or qemu_img_path()
    out = args.out or os.path.join(os.path.dirname(img), "ui_shots", "01_desktop.png")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    # kill any previous
    try:
        q = wait_qmp(2)
        if q:
            q.cmd("quit")
            q.close()
            time.sleep(1)
    except Exception:
        pass
    launch(img)
    q = wait_qmp(40)
    if not q:
        print("[ui_test] FAIL: QMP not up")
        return 2
    # wait for boot: poll screenshots until non-uniform
    ppm = out + ".ppm"
    deadline = time.time() + 60
    size = None
    while time.time() < deadline:
        try:
            q.screendump(ppm)
        except Exception:
            time.sleep(1)
            continue
        if convert_ppm_png(ppm, out):
            from PIL import Image
            im = Image.open(out).convert("RGB")
            w, h = im.size
            cols = im.getcolors(maxcolors=1000000)
            # 引导中: 屏幕基本单色(黑); 进入桌面后颜色变多
            if cols is not None and len(cols) > 8:
                size = (w, h)
                break
        time.sleep(1.5)
    if ppm and os.path.exists(ppm):
        try:
            os.remove(ppm)
        except Exception:
            pass
    if not size:
        print("[ui_test] WARN: boot wait timed out, saved last frame anyway")
        size = convert_ppm_png(ppm, out) if os.path.exists(ppm) else None
    print("[ui_test] desktop shot: %s  size=%s" % (out, size))
    q.close()
    return 0


def shot(args):
    q = wait_qmp(10)
    if not q:
        print("[ui_test] QEMU not running"); return 2
    out = args.out
    os.makedirs(os.path.dirname(out), exist_ok=True) if os.path.dirname(out) else None
    ppm = out + ".ppm"
    q.screendump(ppm)
    size = convert_ppm_png(ppm, out)
    if os.path.exists(ppm):
        os.remove(ppm)
    print("[ui_test] shot: %s size=%s" % (out, size))
    q.close()
    return 0


def key(args):
    v = get_vnc()
    ks = KEYSYM.get(args.q)
    v.tap(ks if ks is not None else ord(args.q.lower()))
    v.close()
    print("[ui_test] key: %s" % args.q)
    return 0


def type_str(args):
    v = get_vnc()
    for ch in args.s:
        ks = KEYSYM.get(ch, ord(ch))
        v.tap(ks)
    v.close()
    print("[ui_test] typed: %s" % args.s)
    return 0


def click(args):
    v = get_vnc()
    v.click(args.x, args.y, args.btn)
    v.close()
    print("[ui_test] click (%d,%d) %s" % (args.x, args.y, args.btn))
    return 0


def move(args):
    v = get_vnc()
    v.move(args.x, args.y)
    v.close()
    return 0


def drag(args):
    v = get_vnc()
    v.drag(args.x, args.y, args.x2, args.y2)
    v.close()
    print("[ui_test] drag (%d,%d)->(%d,%d)" % (args.x, args.y, args.x2, args.y2))
    return 0


def dclick(args):
    v = get_vnc()
    v.click(args.x, args.y, args.btn)
    time.sleep(0.08)
    v.click(args.x, args.y, args.btn)
    v.close()
    print("[ui_test] dclick (%d,%d)" % (args.x, args.y))
    return 0


def wait_ms(args):
    time.sleep(args.ms / 1000.0)
    return 0


def kill(args):
    q = wait_qmp(5)
    if q:
        q.cmd("quit")
        q.close()
        print("[ui_test] quit sent")
    else:
        print("[ui_test] QEMU not running")
    return 0


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("boot"); p.add_argument("--img"); p.add_argument("--out")
    p = sub.add_parser("shot"); p.add_argument("--out", required=True)
    p = sub.add_parser("key"); p.add_argument("--q", required=True)
    p = sub.add_parser("type"); p.add_argument("--s", required=True)
    p = sub.add_parser("click"); p.add_argument("--x", type=int, required=True)
    p.add_argument("--y", type=int, required=True); p.add_argument("--btn", default="left")
    p = sub.add_parser("move"); p.add_argument("--x", type=int, required=True)
    p.add_argument("--y", type=int, required=True)
    p = sub.add_parser("drag"); p.add_argument("--x", type=int, required=True)
    p.add_argument("--y", type=int, required=True)
    p.add_argument("--x2", type=int, required=True); p.add_argument("--y2", type=int, required=True)
    p = sub.add_parser("dclick"); p.add_argument("--x", type=int, required=True)
    p.add_argument("--y", type=int, required=True); p.add_argument("--btn", default="left")
    p = sub.add_parser("wait"); p.add_argument("--ms", type=int, required=True)
    sub.add_parser("kill")
    args = ap.parse_args()
    f = dict(boot=boot, shot=shot, key=key, type=type_str, click=click,
             move=move, drag=drag, dclick=dclick, wait=wait_ms, kill=kill)[args.cmd]
    return f(args) or 0


if __name__ == "__main__":
    raise SystemExit(main())

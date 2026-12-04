#!/usr/bin/env python3
"""verify_nmi.py - K2-G3/G4: QEMU monitor 注入 NMI。

首次 NMI 记录现场并继续; 累计超过阈值(3)后转 panic 并输出 dump=serial-only。
退出码: 0=PASS, 2=环境错误, 3=断言失败。
"""
import argparse
import os
import socket
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from host_platform import detect  # noqa: E402

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
BOOT = b"FSOS_BOOT_OK"


def wait_serial(path, needle, timeout):
    data = b""
    deadline = time.time() + timeout
    while time.time() < deadline:
        time.sleep(0.5)
        try:
            with open(path, "rb") as stream:
                data = stream.read()
            if needle in data:
                break
        except OSError:
            pass
    return data


def main():
    ap = argparse.ArgumentParser(description="NMI 注入与 panic 转储验证")
    ap.add_argument("image", nargs="?", default="output/image.img")
    ap.add_argument("--output", default="build/gates/K2")
    ap.add_argument("--inject", type=int, default=2)
    ap.add_argument("--timeout", type=int, default=60)
    args = ap.parse_args()

    out = os.path.abspath(args.output)
    os.makedirs(out, exist_ok=True)
    serial = os.path.join(out, "serial-nmi-%d.log" % args.inject)
    if os.path.exists(serial):
        os.remove(serial)

    qemu = detect().resolve_tool(["qemu-system-x86_64", "qemu-system-x86_64.exe"])
    if not qemu:
        print("[nmi] FAIL: QEMU not found")
        return 2
    img = args.image if os.path.isabs(args.image) else os.path.join(REPO, args.image)
    port = 12440
    cmd = [qemu, "-drive", "file=%s,format=raw" % img.replace("\\", "/"),
           "-serial", "file:" + serial, "-m", "256", "-display", "none",
           "-no-reboot", "-monitor", "tcp:127.0.0.1:%d,server,nowait" % port]
    q = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if BOOT not in wait_serial(serial, BOOT, args.timeout):
            print("[nmi] FAIL: boot sentinel missing")
            return 3
        sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        try:
            time.sleep(0.3)
            try:
                sock.recv(4096)
            except OSError:
                pass
            for _ in range(args.inject):
                sock.sendall(b"nmi\n")
                time.sleep(0.6)
        finally:
            sock.close()
        data = wait_serial(serial, b"[nmi] count=", 15)
        text = data.decode("utf-8", errors="replace")
        count = text.count("[nmi] count=")
        dumped = "[dump] reason=nmi" in text and "dump=serial-only" in text
        print("[nmi] injected=%d seen=%d dump=%s" % (args.inject, count, dumped))
        if count < args.inject:
            return 3
        if args.inject > 3 and not dumped:
            return 3
        return 0
    finally:
        q.terminate()
        try:
            q.wait(timeout=5)
        except subprocess.TimeoutExpired:
            q.kill()


if __name__ == "__main__":
    raise SystemExit(main())
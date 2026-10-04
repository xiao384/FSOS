#!/usr/bin/env python3
"""Boot FSOS, open terminal, run `vtest` (VFS self-test) and capture the result."""
import os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fsos_gui_shot as G
import _verify_redraw as V


def login():
    s = G.qmp_connect(G.QMP_PORT)
    G.qmp_send_key(s, ["ret"]); time.sleep(0.4)
    for ch in "admin":
        G.qmp_send_key(s, [ch]); time.sleep(0.2)
    G.qmp_send_key(s, ["ret"]); time.sleep(4.0)
    s.close()


def type_str(s, txt, d=0.15):
    for ch in txt:
        G.qmp_send_key(s, [ch]); time.sleep(d)


def main():
    proc = V.launch_qemu()
    try:
        if not V.wait_boot():
            return 1
        time.sleep(1.0)
        login()
        v = V.VNC(G.VNC_PORT)
        v.move([(10, 10), (630, 470), (10, 10)])
        time.sleep(0.6)
        v.click(223, 448)        # 打开/聚焦终端
        time.sleep(1.6)
        s = G.qmp_connect(G.QMP_PORT)
        type_str(s, "vtest", d=0.2)
        time.sleep(0.4)
        G.qmp_send_key(s, ["ret"]); time.sleep(2.0)
        v.cap(os.path.join(V.OUTDIR, "shot_vtest.png"))
        time.sleep(1.0)
        v.cap(os.path.join(V.OUTDIR, "shot_vtest2.png"))
        s.close()
        v.close()
        print("[vtest_shot] done")
        return 0
    finally:
        try:
            proc.terminate()
        except Exception:
            pass
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())

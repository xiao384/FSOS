#!/usr/bin/env python3
"""Boot FSOS, log in, open terminal, type Linux commands, capture screenshots."""
import os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fsos_gui_shot as G
import _verify_redraw as V

DOCK_X = int(os.environ.get("DOCK_X", "563"))
DOCK_Y = int(os.environ.get("DOCK_Y", "660"))

# 字符 -> QKeyCode 序列
_SPECIAL = {
    ' ': ["spc"], '\n': ["ret"], '\r': ["ret"], '-': ["minus"], '=': ["equal"],
    '.': ["dot"], ',': ["comma"], '/': ["slash"], ';': ["semicolon"],
    "'": ["apostrophe"], '`': ["grave_accent"], '[': ["bracket_left"],
    ']': ["bracket_right"], '\\': ["backslash"],
    '$': ["shift", "4"], '|': ["shift", "backslash"], '>': ["shift", "dot"],
    '<': ["shift", "comma"], '!': ["shift", "1"], '#': ["shift", "3"],
    ':': ["shift", "semicolon"], '"': ["shift", "apostrophe"], '*': ["shift", "8"],
    '(': ["shift", "9"], ')': ["shift", "0"], '_': ["shift", "minus"],
    '&': ["shift", "7"], '%': ["shift", "5"], '+': ["shift", "equal"],
    '~': ["shift", "grave_accent"], '+': ["shift", "equal"],
}


def keys_for(ch):
    if ch in _SPECIAL:
        return _SPECIAL[ch]
    if 'A' <= ch <= 'Z':
        return ["shift", ch.lower()]
    return [ch]


def login():
    s = G.qmp_connect(G.QMP_PORT)
    G.qmp_send_key(s, ["ret"]); time.sleep(0.4)
    for ch in "admin":
        G.qmp_send_key(s, [ch]); time.sleep(0.2)
    G.qmp_send_key(s, ["ret"]); time.sleep(4.0)
    s.close()


def type_str(s, txt, d=0.10):
    for ch in txt:
        G.qmp_send_key(s, keys_for(ch)); time.sleep(d)


def send(s, txt):
    type_str(s, txt)
    time.sleep(0.3)
    G.qmp_send_key(s, ["ret"]); time.sleep(1.2)


def main():
    proc = V.launch_qemu()
    try:
        if not V.wait_boot():
            return 1
        time.sleep(1.0)
        login()
        v = V.VNC(G.VNC_PORT)
        s = G.qmp_connect(G.QMP_PORT)
        # Ctrl+Alt+T 打开终端 (WM 窗口应用)
        G.qmp_send_key(s, ["ctrl", "alt", "t"])
        time.sleep(2.0)
        v.cap(os.path.join(V.OUTDIR, "shot_term_open.png"))

        send(s, "ls");                         v.cap(os.path.join(V.OUTDIR, "shot_term_ls.png"))
        send(s, "pwd")
        send(s, "env")
        send(s, "ls bin")                      # 带参数 (测试空格)
        v.cap(os.path.join(V.OUTDIR, "shot_term_cmds.png"))
        if os.environ.get("MORE"):
            send(s, "ls -l /")
            send(s, "echo hello world")
            send(s, "mkdir /tmp/demo")
            send(s, "echo hi > /tmp/demo/a.txt")   # 重定向
            send(s, "cat /tmp/demo/a.txt")
            send(s, "mkdir /tmp/demo2 && ls /tmp") # &&
            v.cap(os.path.join(V.OUTDIR, "shot_term_more.png"))
            send(s, "ls / | head -n 4")            # 管道
            send(s, "cd /tmp/demo")
            send(s, "pwd")
            send(s, "cat a.txt | grep hi")         # 管道 + grep
            send(s, "uname -a")
            send(s, "rm /tmp/demo/a.txt")
            send(s, "ls /tmp/demo")
            v.cap(os.path.join(V.OUTDIR, "shot_term_more2.png"))
        if os.environ.get("NET"):
            send(s, "ifconfig")                     # 网卡/MAC/IP/网关/DNS
            time.sleep(1.0)
            send(s, "ping -c 2 10.0.2.2")           # QEMU user-net 网关
            time.sleep(3.0)
            send(s, "arp")
            time.sleep(1.0)
            v.move([(400, 300), (900, 200), (400, 300)])
            time.sleep(1.0)
            v.cap(os.path.join(V.OUTDIR, "shot_term_net.png"))
            time.sleep(5.0)                       # 等 VNC 帧追上
            v.move([(420, 320), (880, 240), (420, 320)])
            time.sleep(1.5)
            v.cap(os.path.join(V.OUTDIR, "shot_term_net2.png"))
        if os.environ.get("RUNELF"):
            send(s, "ls")                   # 确认 FORK.ELF 已注入
            send(s, "run HELLO.ELF")        # Linuxulator: 输出应进终端窗口 (TTY 桥)
            time.sleep(2.0)
            send(s, "run FORK.ELF")         # 阶段3: fork/wait4
            time.sleep(3.0)
            send(s, "run EXEC.ELF")         # 阶段3: execve 替换映像
            time.sleep(3.0)
            send(s, "bb")                   # 阶段6: 静态 busybox (applet 列表)
            time.sleep(4.0)
            send(s, "bb echo hello-from-busybox")   # 真实 Linux echo applet
            send(s, "bb uname -a")                  # 真实 Linux uname applet
            send(s, "bb ls /")                      # 真实 Linux ls applet
            time.sleep(2.5)
            v.move([(400, 300), (900, 200), (400, 300)])   # 抖动鼠标触发 WM 重绘
            time.sleep(1.5)
            v.cap(os.path.join(V.OUTDIR, "shot_term_bb.png"))
            send(s, "ddump /")                      # 内核侧诊断: fd 枚举
            time.sleep(1.5)
            send(s, "ttydbg")                       # 开启 TTY 字节转储
            send(s, "bb ls /")                      # 转储 busybox ls 的原始输出
            time.sleep(2.5)
            send(s, "ttydbg")                       # 关闭
            time.sleep(0.5)
            send(s, "bb ls -l /")                   # busybox 长格式
            time.sleep(2.5)
            send(s, "ls -l /")                      # 原生 ls -l (真实 mode/size)
            time.sleep(1.5)
            # 滚动验证: 先造多行输出, 再 PageUp 看历史, PageDown 回到最新
            send(s, "help")
            time.sleep(1.0)
            G.qmp_send_key(s, ["pgup"]); time.sleep(0.5)
            G.qmp_send_key(s, ["pgup"]); time.sleep(0.5)
            G.qmp_send_key(s, ["pgup"]); time.sleep(0.8)
            v.move([(500, 300), (700, 320), (500, 300)]); time.sleep(0.6)
            v.cap(os.path.join(V.OUTDIR, "shot_term_scrollup.png"))
            for _ in range(6):
                G.qmp_send_key(s, ["pgdn"]); time.sleep(0.25)
            time.sleep(0.6)
            v.cap(os.path.join(V.OUTDIR, "shot_term_scrolldown.png"))
            send(s, "bb cat /etc/hostname")         # 真实 cat applet
            time.sleep(2.0)
            send(s, "echo ----done----")    # 触发终端处理与重绘
            time.sleep(1.5)
            v.move([(500, 250), (800, 350), (500, 250)])
            time.sleep(1.5)
            v.cap(os.path.join(V.OUTDIR, "shot_term_elf.png"))
        s.close()
        v.close()
        print("[term_shot] done")
        return 0
    finally:
        try: proc.terminate()
        except Exception: pass
        try: proc.wait(timeout=5)
        except Exception: proc.kill()


if __name__ == "__main__":
    sys.exit(main())

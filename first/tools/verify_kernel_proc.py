#!/usr/bin/env python3
"""verify_kernel_proc.py - K0-G5/G6/G7 真实启动后的 /proc 读回。

复用 GUI 验收探针（DesktopVM + GuestProbe），在真实 QEMU 启动的桌面终端里
执行 cat/tail，读取渲染后的终端行并断言；不修改内核，也不信任宿主拼串。
退出码: 0=PASS, 1=断言失败, 2=参数/环境错误, 4=工具链缺失。
"""
import argparse
import json
import os
import pathlib
import time

from runtime_probe import GuestProbe, fixture
from verify_gui import DesktopVM
from verify_connectivity import wait_for
from verify_ui_stability import font_table, terminal_lines

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, ".."))

CHECKS = {
    "meminfo": {
        "command": "cat /proc/meminfo",
        "required": ("MemTotal:", "MemFree:", "Slab:", "PageTables:",
                     "MemWatermark:", "MemOOM:"),
    },
    "selfcheck": {
        "command": "cat /proc/selfcheck",
        "required": ("[selftest] name=memtopo", "[selftest] name=fsmount"),
    },
    "stat": {
        "command": "cat /proc/self/stat",
        "required": ("(fsos) R",),
    },
    "kmsg": {
        "command": "tail -n 8 /proc/kmsg",
        "required": ("INFO ",),
    },
    "syscall_profile": {
        "command": "cat /proc/syscall_profile",
        "required": ("nr=", "unimplemented="),
    },
    "sched_diag": {
        "command": "cat /proc/sched_diag",
        "required": ("events=", "longest_wait_ms=", "sleep_drift_permille="),
    },
    "kallsyms": {
        "command": "cat /proc/kallsyms",
        "required": ("0 T paging_init",),
    },
    "trace": {
        "command": "cat /proc/trace",
        "required": (),
    },
}


def _enter(vm, command):
    """按 QEMU qcode 注入一次完整命令并回车（与 verify_linux_terminal 同口径）。"""
    for char in command:
        shifted = char in "$|>_" or char.isupper()
        key = {" ": "spc", "/": "slash", "-": "minus", ".": "dot", "=": "equal",
               "'": "apostrophe", "$": "4", "|": "backslash", ">": "dot",
               "_": "minus"}.get(char, char.lower())
        if shifted:
            vm.command("input-send-event", events=[{"type": "key", "data": {
                "down": True, "key": {"type": "qcode", "data": "shift"}}}])
        for down in (True, False):
            vm.command("input-send-event", events=[{"type": "key", "data": {
                "down": down, "key": {"type": "qcode", "data": key}}}])
        if shifted:
            vm.command("input-send-event", events=[{"type": "key", "data": {
                "down": False, "key": {"type": "qcode", "data": "shift"}}}])
        time.sleep(0.025)
    vm.key("ret")


def verify(image, output, checks):
    out = pathlib.Path(output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    disk = fixture(image, out / "test-only.img", 640, 480)
    vm = DesktopVM(disk, out, extra_args=["-nic", "none"])
    probe = GuestProbe(vm)
    font = font_table()
    report = {"checks": {}}
    try:
        serial = out / "serial.log"
        wait_for(lambda: serial.exists() and b"FSOS_BOOT_OK" in serial.read_bytes(),
                 "boot", timeout=90)
        vm.key("ctrl-alt-t")
        wait_for(lambda: probe.app(13).open, "terminal", timeout=60)
        time.sleep(1)
        for name in checks:
            spec = CHECKS[name]
            _enter(vm, "clear")
            time.sleep(0.2)
            _enter(vm, spec["command"])
            time.sleep(1.5)
            lines = terminal_lines(probe, font)
            joined = "\n".join(lines)
            missing = [token for token in spec["required"] if token not in joined]
            report["checks"][name] = {
                "command": spec["command"],
                "ok": not missing,
                "missing": missing,
                "lines": lines,
            }
            if missing:
                raise AssertionError("%s missing %s\n%s" % (name, missing, joined))
        report["verdict"] = "PASS"
    finally:
        report.setdefault("verdict", "FAIL")
        (out / "results.json").write_text(
            json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        vm.close()


def main():
    ap = argparse.ArgumentParser(description="真实启动后 /proc 读回 (K0-G5/G6/G7)")
    ap.add_argument("image", nargs="?", default="output/image.img")
    ap.add_argument("--output", default="build/gates/K0/proc")
    ap.add_argument("--checks", default=",".join(CHECKS))
    args = ap.parse_args()

    checks = [item.strip() for item in args.checks.split(",") if item.strip()]
    unknown = [item for item in checks if item not in CHECKS]
    if unknown:
        print("[proc] FAIL: unknown checks %s" % ",".join(unknown))
        return 2
    image = args.image if os.path.isabs(args.image) else os.path.join(REPO, args.image)
    if not os.path.isfile(image):
        print("[proc] FAIL: missing %s" % image)
        return 2
    try:
        verify(image, args.output, checks)
    except AssertionError as exc:
        print("[proc] FAIL: %s" % exc)
        return 1
    except Exception as exc:
        print("[proc] FAIL: %s: %s" % (type(exc).__name__, exc))
        return 1
    print("[proc] PASS: %s" % ",".join(checks))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
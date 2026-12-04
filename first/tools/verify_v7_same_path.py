#!/usr/bin/env python3
"""S0.4 V7 同路径静态门禁：检测 kernel 中是否仍存在替换式测试宏。

S0 阶段预期 FAIL（linux_ld.c / linux_elf_loader.c 仍有 TEST_HOOKS 分支），
S1 删除后应转 PASS。退出码：0=PASS（无宏），1=FAIL（仍有宏）。
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]   # first/
PATTERN = re.compile(r"LINUX_(?:LD|ELF)_TEST_HOOKS")


def scan():
    hits = []
    for ext in ("*.c", "*.h"):
        for p in (ROOT / "kernel").rglob(ext):
            try:
                lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
            except OSError:
                continue
            for i, line in enumerate(lines, 1):
                if PATTERN.search(line):
                    hits.append((p.relative_to(ROOT).as_posix(), i, line.strip()))
    return hits


def main():
    hits = scan()
    if hits:
        print("[v7-same-path] FAIL: 仍存在替换式测试宏 %d 处（S1 需删除）" % len(hits))
        for f, l, s in hits:
            print("  %s:%d: %s" % (f, l, s))
        return 1
    print("[v7-same-path] PASS: kernel 中无 LINUX_LD_TEST_HOOKS / LINUX_ELF_TEST_HOOKS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
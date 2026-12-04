#!/usr/bin/env python3
"""S0.3 fail-closed 扫描器：检测 switch case 中"无条件 return 0 且无副作用调用"的桩。

命中即记录；`--fail-on-violation` 时违规非空退出码 1（供 G5）。
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]   # first/
TARGETS = [
    "kernel/core/linux.c",
    "kernel/core/linux_socket.c",
    "kernel/core/linux_ipc.c",
    "kernel/core/port.c",   # P0.8: 端口命名空间纳入 fail-closed 审计
]
SIDE_EFFECTS = (
    "vfs_", "paging_", "sched_", "net_", "xmit", "memcpy", "notify", "syslog",
    "ata_", "gfx_", "devfs_", "procfs_", "sysfs_", "kheap_", "pmm_",
    "linux_epoll_", "linux_unix_", "linux_socket_", "user_", "pmm_alloc",
)


def _check(case, line, body, rel):
    stmts = [s.strip() for _, s in body if s.strip() and not s.strip().startswith("//")]
    if not stmts:
        return []
    if not all(s.startswith("return 0;") or s == "break;" for s in stmts):
        return []
    joined = " ".join(stmts)
    if any(k in joined for k in SIDE_EFFECTS):
        return []
    if "@fail-closed-exempt" in joined:
        return []
    return [{"file": rel, "line": line, "case": case,
             "reason": "无条件 return 0 且无副作用调用"}]


def scan_file(path):
    rel = path.relative_to(ROOT).as_posix()
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    hits = []
    cur_cases, cur_line, body = [], 0, []
    for i, line in enumerate(lines, 1):
        m = re.match(r"\s*case\s+([0-9A-Za-z_]+)\s*:(.*)$", line)
        if m:
            # 新 case：若此前已收集到 body 则结算；否则视为连续 fallthrough，累积 case 号
            if body:
                hits.extend(_check(",".join(cur_cases), cur_line, body, rel))
                body = []
                cur_cases = [m.group(1)]
            else:
                cur_cases.append(m.group(1))
            if cur_line == 0:
                cur_line = i
            rest = m.group(2).strip()
            if rest:
                body.append((i, rest))
        elif cur_cases:
            if re.match(r"\s*(default|case)\b", line) or line.strip() == "}":
                if body:
                    hits.extend(_check(",".join(cur_cases), cur_line, body, rel))
                cur_cases, cur_line, body = [], 0, []
            else:
                body.append((i, line))
    if cur_cases and body:
        hits.extend(_check(",".join(cur_cases), cur_line, body, rel))
    return hits


def scan():
    out = []
    for t in TARGETS:
        p = ROOT / t
        if p.is_file():
            out.extend(scan_file(p))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--fail-on-violation", action="store_true")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()
    hits = scan()
    if args.json:
        print(json.dumps(hits, ensure_ascii=False, indent=2))
    else:
        print("[fail-closed] 违规 %d 处" % len(hits))
        for h in hits:
            print("  %(file)s:%(line)d case %(case)s — %(reason)s" % h)
    if args.fail_on_violation and hits:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
#!/usr/bin/env python3
"""S0.2 能力台账生成器：解析 spec 的 62 项 FR-*，产出台账并校验。

--check 模式供 G6 门禁：校验失败退出码 1。
"""
import argparse
import datetime
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]          # project root
SPEC = ROOT / ".codeartsdoer/specs/os_prerequisites/spec.md"
LEDGER = ROOT / "first" / "build" / "capability_ledger.json"
PATTERN = re.compile(r"FR-(BASE|FS|PROC|L|NET|GFX|W)-(\d{2})")

# spec 5.1.1 盘点：Linux 侧多数部分具备，Windows 侧全部缺失
STATE = {
    "BASE": "部分具备", "FS": "部分具备", "PROC": "部分具备",
    "L": "部分具备", "NET": "部分具备", "GFX": "部分具备", "W": "缺失",
}
VALID_STATES = ("已具备", "部分具备", "缺失", "待决策")
VALID_WORK = ("S", "M", "L", "XL")


def build_ledger():
    text = SPEC.read_text(encoding="utf-8", errors="replace")
    ids = sorted({m.group(0) for m in PATTERN.finditer(text)})
    items = []
    for fid in ids:
        dom = fid.split("-")[1]
        items.append({
            "id": fid, "name": fid, "state": STATE.get(dom, "缺失"),
            "dependencies": [], "evidence": [], "phase": "P0",
            "work": "M", "gate_assertion": "spec 2.14",
        })
    return {
        "items": items, "baseline": {"pass": 845, "fail": 24, "skip": 1},
        "exemptions": [], "targets": [],
        "generated_at": datetime.datetime.now().isoformat(timespec="seconds"),
    }


def validate_ledger(ledger):
    errs = []
    items = ledger.get("items") or []
    if len(items) != 62:
        errs.append("items count %d != 62" % len(items))
    seen = set()
    for it in items:
        fid = it.get("id") or ""
        if not PATTERN.fullmatch(fid):
            errs.append("bad id %r" % fid)
        if fid in seen:
            errs.append("duplicate id %s" % fid)
        seen.add(fid)
        if it.get("state") not in VALID_STATES:
            errs.append("bad state %r for %s" % (it.get("state"), fid))
        if it.get("work") not in VALID_WORK:
            errs.append("bad work %r for %s" % (it.get("work"), fid))
        for ev in it.get("evidence") or []:
            bk = ev.get("build_kind")
            if bk not in ("生产", "测试", "未验证"):
                errs.append("bad evidence build_kind %r for %s" % (bk, fid))
            elif bk == "测试":
                errs.append("%s: evidence 仅测试构建（须生产构建证据）" % fid)
            if not ev.get("command"):
                errs.append("%s: evidence 缺 command" % fid)
    # 依赖无环
    graph = {it["id"]: list(it.get("dependencies") or []) for it in items}
    color = {}

    def dfs(u, stack):
        color[u] = 1
        for v in graph.get(u, []):
            if v not in graph:
                continue
            if color.get(v) == 1:
                errs.append("dependency cycle: " + " -> ".join(stack + [v]))
                return
            if color.get(v) is None:
                dfs(v, stack + [v])
        color[u] = 2

    for u in graph:
        if color.get(u) is None:
            dfs(u, [u])
    return errs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--phase", default=None)
    args = ap.parse_args()
    if args.check:
        if not LEDGER.is_file():
            print("[ledger] FAIL: %s 不存在" % LEDGER)
            return 1
        ledger = json.loads(LEDGER.read_text(encoding="utf-8"))
        errs = validate_ledger(ledger)
        if errs:
            print("[ledger] FAIL: %d 项违规" % len(errs))
            for e in errs:
                print("  " + e)
            return 1
        print("[ledger] PASS: 62 项齐全、命名合法、依赖无环")
        return 0
    ledger = build_ledger()
    LEDGER.parent.mkdir(parents=True, exist_ok=True)
    LEDGER.write_text(json.dumps(ledger, ensure_ascii=False, indent=2), encoding="utf-8")
    errs = validate_ledger(ledger)
    print("[ledger] 生成 %s：%d 项，违规 %d" % (LEDGER, len(ledger["items"]), len(errs)))
    for e in errs:
        print("  " + e)
    return 1 if errs else 0


if __name__ == "__main__":
    sys.exit(main())
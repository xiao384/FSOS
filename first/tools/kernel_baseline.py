#!/usr/bin/env python3
"""kernel_baseline.py - kernel_completion K0-T1 基线复采与差异登记

只新增门禁产物, 不改产品/测试代码:
  first/build/gates/K0/baseline-k0.json
  first/build/gates/K0/baseline-diff.md
  first/build/gates/K0/worktree-k0.txt
  first/build/gates/K0/baseline.log / verify-bios.log / verify-uefi.log
  first/build/gates/K0/serial.log / full-baseline.log

口径与 first/tools/parity_baseline.py 同源（本脚本直接复用其采集函数与
`kernel ends at LBA` 解析），旧 M0 冻结文件只读。
"""
from __future__ import annotations

import hashlib
import json
import pathlib
import re
import sys
import datetime

TOOLS = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import parity_baseline as pb  # noqa: E402

K0 = pb.REPO / "build" / "gates" / "K0"
M0 = pb.REPO / "build" / "gates" / "M0"
M0_FROZEN = M0 / "baseline-frozen.json"
M0_SHA_FILE = pathlib.Path(str(M0_FROZEN) + ".sha256")
SECTOR_LIMIT = 4150


def _write(name, text):
    (K0 / name).write_text(text, encoding="utf-8")


def run_build():
    duration, code, output = pb._run([sys.executable, "tools/fsos.py", "build"],
                                     cwd=pb.REPO, timeout=1200)
    _write("baseline.log", output)
    ok = code == 0 and "=== PASS ===" in output
    sectors = None
    match = re.search(r"kernel ends at LBA (\d+)", output)
    if match:
        sectors = int(match.group(1))
    elif (pb.REPO / "output" / "kernel.bin").is_file():
        size = (pb.REPO / "output" / "kernel.bin").stat().st_size
        sectors = (size + 511) // 512 + 1
    image = pb.REPO / "output" / "image.img"
    return {
        "ok": ok, "rc": code, "duration_s": round(duration, 2),
        "kernel_sectors": sectors, "kernel_sector_limit": SECTOR_LIMIT,
        "kernel_sector_ok": sectors is not None and sectors <= SECTOR_LIMIT,
        "image_sha256": pb.sha256_file(image) if image.is_file() else None,
        "image_size": image.stat().st_size if image.is_file() else None,
    }


def run_verify(firmware):
    if firmware == "bios":
        args = [sys.executable, "tools/fsos.py", "verify", "--timeout", "30", "--no-gdb"]
        timeout = 240
    else:
        args = [sys.executable, "tools/fsos.py", "verify", "output/uefi_disk.img",
                "--firmware", "uefi", "--resolution", "1920x1080",
                "--display-device", "std", "--vgamem-mb", "32",
                "--settle", "8", "--timeout", "60", "--no-gdb"]
        timeout = 300
    duration, code, output = pb._run(args, cwd=pb.REPO, timeout=timeout)
    _write("verify-%s.log" % firmware, output)
    report = None
    disp = ""
    match = re.search(r"\[verify\] display report: (.+)", output)
    if match:
        report = match.group(1).strip()
        try:
            data = json.loads(pathlib.Path(report).read_text(encoding="utf-8"))
            text = pathlib.Path(data["serial"]).read_text(encoding="utf-8", errors="replace")
            disp = next((line for line in text.splitlines()
                         if line.startswith("[disp] path=")), "")
        except (OSError, KeyError, ValueError):
            disp = ""
    return {"ok": code == 0 and "FSOS_BOOT_OK" in output, "rc": code,
            "duration_s": round(duration, 2), "disp": disp, "report": report}


def run_tests():
    duration, code, output = pb._run(
        [sys.executable, "-m", "unittest", "discover", "-p", "test_*.py"],
        cwd=pb.REPO / "tools" / "tests", timeout=2400)
    _write("full-baseline.log", output)
    match = re.search(r"Ran (\d+) tests in ([\d.]+)s", output)
    total = int(match.group(1)) if match else 0
    failures = int(re.search(r"failures=(\d+)", output).group(1)) if "failures=" in output else 0
    errors = int(re.search(r"errors=(\d+)", output).group(1)) if "errors=" in output else 0
    skipped = int(re.search(r"skipped=(\d+)", output).group(1)) if "skipped=" in output else 0
    failed = re.findall(r"^(?:FAIL|ERROR): (\S+ \(.+?\))", output, re.M)
    fail = failures + errors
    return {"total": total, "pass": total - fail - skipped, "fail": fail,
            "skip": skipped, "failed_cases": failed,
            "duration_s": round(duration, 2), "rc": code}


def main():
    K0.mkdir(parents=True, exist_ok=True)
    worktree = pb.collect_worktree()
    status = pb._run(["git", "status", "--porcelain"], cwd=pb.ROOT, timeout=120)[2]
    _write("worktree-k0.txt", status)
    old_digest = M0_SHA_FILE.read_text(encoding="utf-8").split()[0] if M0_SHA_FILE.is_file() else ""
    old_now = pb.sha256_file(M0_FROZEN) if M0_FROZEN.is_file() else ""
    old_record = json.loads(M0_FROZEN.read_text(encoding="utf-8")) if M0_FROZEN.is_file() else {}

    build = run_build()
    bios = run_verify("bios")
    uefi = run_verify("uefi")
    tests = run_tests()
    _write("serial.log", "\n".join(
        ["[disp-bios] " + bios["disp"], "[disp-uefi] " + uefi["disp"]]) + "\n")

    record = {
        "commit": worktree["commit"],
        "timestamp": datetime.datetime.now().isoformat(timespec="seconds"),
        "host": "%s/%s" % (sys.platform, "x86_64"),
        "total": tests["total"], "pass": tests["pass"],
        "fail": tests["fail"], "skip": tests["skip"],
        "failed_cases": tests["failed_cases"],
        "duration_s": tests["duration_s"],
        "build_ok": build["ok"], "boot_ok": bios["ok"] and uefi["ok"],
        "toolchain": pb.collect_toolchain(),
        "worktree": worktree,
        "build": build,
        "boot": {"bios": bios, "uefi": uefi},
        "commands": {
            "build": "python first/tools/fsos.py build",
            "verify_bios": "python first/tools/fsos.py verify --timeout 30 --no-gdb",
            "verify_uefi": "python first/tools/fsos.py verify output/uefi_disk.img "
                           "--firmware uefi --resolution 1920x1080 --display-device std "
                           "--vgamem-mb 32 --settle 8 --timeout 60 --no-gdb",
            "tests": "python -m unittest discover -p \"test_*.py\" (cwd=first/tools/tests)",
        },
        "old_frozen_sha256": old_digest,
        "old_frozen_sha256_now": old_now,
        "old_frozen_unchanged": old_digest == old_now,
        "batch": "kernel_completion",
        "supersedes": "first/build/gates/M0/baseline-frozen.json",
    }
    payload = json.dumps(record, sort_keys=True, ensure_ascii=False).encode("utf-8")
    record["sha256"] = hashlib.sha256(payload).hexdigest()
    path = K0 / "baseline-k0.json"
    path.write_text(json.dumps(record, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")
    pb.write_sha256(path)

    old_cases = set(old_record.get("failed_cases", []))
    new_cases = set(tests["failed_cases"])
    dock = [case for case in tests["failed_cases"] if "(test_dock_" in case]
    diff = [
        "# K0-T1 基线差异登记", "",
        "| 指标 | M0 冻结 | K0 复采 | 变化 |",
        "| --- | --- | --- | --- |",
        "| total | %d | %d | %+d |" % (old_record.get("total", 0), tests["total"], tests["total"] - old_record.get("total", 0)),
        "| pass | %d | %d | %+d |" % (old_record.get("pass", 0), tests["pass"], tests["pass"] - old_record.get("pass", 0)),
        "| fail | %d | %d | %+d |" % (old_record.get("fail", 0), tests["fail"], tests["fail"] - old_record.get("fail", 0)),
        "| skip | %d | %d | %+d |" % (old_record.get("skip", 0), tests["skip"], tests["skip"] - old_record.get("skip", 0)),
        "| kernel_sectors | %s | %s | %s |" % (old_record.get("build", {}).get("kernel_sectors"), build["kernel_sectors"], "≤%d %s" % (SECTOR_LIMIT, "OK" if build["kernel_sector_ok"] else "FAIL")),
        "| worktree 条数 | %d | %d | %+d |" % (old_record.get("worktree", {}).get("status_count", 0), worktree["status_count"], worktree["status_count"] - old_record.get("worktree", {}).get("status_count", 0)),
        "",
        "## 差异原因", "",
        "- 新增 `test_par_decisions.py`（M0-T2 决策登记契约，3 项），已计入本轮 total。",
        "- `test_par_baseline_freeze.py`（4 项）已在 M0 冻结时计入，本轮不重复计数。",
        "- 工作树条数变化来自新增门禁脚本与 K0 产物，未执行 stash/clean。",
        "- 内核加固类改动若存在，会体现在 kernel_sectors 与全量结果；本轮以实测为准。",
        "",
        "## 失败集合", "",
        "- K0 失败集合成员与 M0 的 24 项 `test_dock_*` %s。" % ("完全一致" if new_cases == old_cases else "不一致"),
        "- 新增失败：%s" % (sorted(new_cases - old_cases) or "无"),
        "- 消失失败：%s" % (sorted(old_cases - new_cases) or "无"),
        "- dock 失败数：%d（上限 24）" % len(dock),
        "",
        "## 旧冻结文件", "",
        "- 规划期文档写的 `efefff4b…` 为占位值；实际 `.sha256` 记录为 `%s…`。" % old_digest[:12],
        "- 当前文件哈希 `%s…`，%s。" % (old_now[:12], "未被改写" if old_digest == old_now else "已变化，需核查"),
        "",
    ]
    _write("baseline-diff.md", "\n".join(diff))

    checks = {
        "pass>=1004": tests["pass"] >= 1004,
        "skip<=1": tests["skip"] <= 1,
        "dock<=24": len(dock) <= 24,
        "sectors<=4150": build["kernel_sector_ok"],
        "boot_ok": record["boot_ok"],
        "bios_vbe": "path=VBE" in bios["disp"],
        "uefi_gop": "path=GOP" in uefi["disp"],
        "old_frozen_unchanged": old_digest == old_now,
        "counts": tests["pass"] + tests["fail"] + tests["skip"] == tests["total"],
    }
    for name, ok in checks.items():
        print("[k0-baseline] %-22s %s" % (name, "PASS" if ok else "FAIL"))
    print("[k0-baseline] total=%d pass=%d fail=%d skip=%d dock=%d sectors=%s"
          % (tests["total"], tests["pass"], tests["fail"], tests["skip"],
             len(dock), build["kernel_sectors"]))
    print("[k0-baseline] artifacts: %s" % K0)
    return 0 if all(checks.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
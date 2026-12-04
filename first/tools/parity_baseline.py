#!/usr/bin/env python3
"""parity_baseline.py - M0-T1 真基线复核与冻结 (windows_ubuntu_parity)

产物:
  first/build/gates/M0/baseline-frozen.json
  first/build/gates/M0/baseline-frozen.sha256
  first/build/gates/M0/baseline-conflict.md
  first/build/gates/M0/{build,verify-bios,verify-uefi,full-baseline}.log

原则:
  - 冻结以本次现场实测为准, 不复用历史 879/854、914/889、1025/1000 口径。
  - 工作树不干净时记录 worktree_clean=false, 不执行 stash/clean。
  - 失败名单只允许已登记的 test_dock_*; 其它失败由调用方判定 BLOCKED。
"""
from __future__ import annotations

import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time
import datetime

TOOLS = pathlib.Path(__file__).resolve().parent
REPO = TOOLS.parent
ROOT = REPO.parent
OUT = REPO / "build" / "gates" / "M0"
FIELDS = ("commit", "timestamp", "host", "total", "pass", "fail", "skip",
          "failed_cases", "duration_s", "build_ok", "boot_ok", "toolchain",
          "worktree", "sha256")
KNOWN_FAILURE_PREFIX = "test_dock_"
UEFI_DISK = REPO / "output" / "uefi_disk.img"
BIOS_IMAGE = REPO / "output" / "image.img"
KERNEL_SECTOR_LIMIT = 6991


def sha256_file(path, chunk=1024 * 1024):
    digest = hashlib.sha256()
    with pathlib.Path(path).open("rb") as stream:
        while True:
            block = stream.read(chunk)
            if not block:
                break
            digest.update(block)
    return digest.hexdigest()


def write_sha256(path):
    digest = sha256_file(path)
    pathlib.Path(str(path) + ".sha256").write_text(
        "%s  %s\n" % (digest, pathlib.Path(path).name), encoding="utf-8")
    return digest


def counts_consistent(record):
    return record["pass"] + record["fail"] + record["skip"] == record["total"]


def is_known_failure(case):
    # 失败行格式: "<case> (test_dock_<module>.<Class>.<case>)";
    # 用例名本身不带 dock 前缀, 必须匹配测试模块名。
    return ("(" + KNOWN_FAILURE_PREFIX) in case


def _run(args, cwd=None, timeout=None):
    started = time.time()
    try:
        proc = subprocess.run([str(a) for a in args], cwd=str(cwd) if cwd else None,
                              capture_output=True, text=True, encoding="utf-8",
                              errors="replace", timeout=timeout)
        output = (proc.stdout or "") + (proc.stderr or "")
        code = proc.returncode
    except (OSError, subprocess.TimeoutExpired) as exc:
        output = "ERROR: %s\n" % exc
        code = 127
    return time.time() - started, code, output


def _first_line(text):
    for line in (text or "").splitlines():
        if line.strip():
            return line.strip()
    return ""


def collect_toolchain():
    gcc = _first_line(_run(["gcc", "--version"], timeout=30)[2])
    qemu = shutil.which("qemu-system-x86_64")
    if not qemu:
        candidate = pathlib.Path(r"C:\Program Files\qemu\qemu-system-x86_64.exe")
        qemu = str(candidate) if candidate.is_file() else "missing"
    vmware_candidates = [
        shutil.which("vmware"),
        r"C:\Program Files (x86)\VMware\VMware Workstation\vmware.exe",
        r"C:\Program Files\VMware\VMware Workstation\vmware.exe",
    ]
    vmware = next((c for c in vmware_candidates if c and pathlib.Path(c).is_file()), "missing")
    checkenv = _run([sys.executable, "tools/fsos.py", "checkenv"], cwd=REPO, timeout=120)[2]
    return {
        "gcc": gcc or "missing",
        "qemu": qemu,
        "vmware": vmware,
        "python": sys.version.split()[0],
        "checkenv": checkenv.strip(),
    }


def collect_worktree():
    status = _run(["git", "status", "--porcelain"], cwd=ROOT, timeout=120)[2]
    lines = [line for line in status.splitlines() if line.strip()]
    modified = sum(1 for line in lines if line.startswith(" M") or line.startswith("M "))
    untracked = sum(1 for line in lines if line.startswith("??"))
    deleted = sum(1 for line in lines if line.startswith(" D") or line.startswith("D "))
    commit = _first_line(_run(["git", "rev-parse", "HEAD"], cwd=ROOT, timeout=60)[2])
    return {
        "clean": not lines,
        "status_count": len(lines),
        "modified": modified,
        "untracked": untracked,
        "deleted": deleted,
        "stash_or_clean": False,
        "commit": commit,
        "sample": lines[:20],
    }


def run_build():
    duration, code, output = _run([sys.executable, "tools/fsos.py", "build"],
                                  cwd=REPO, timeout=900)
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "build.log").write_text(output, encoding="utf-8")
    ok = code == 0 and "=== PASS ===" in output
    sectors = None
    match = re.search(r"kernel ends at LBA (\d+)", output)
    if match:
        sectors = int(match.group(1))
    elif (REPO / "output" / "kernel.bin").is_file():
        size = (REPO / "output" / "kernel.bin").stat().st_size
        sectors = (size + 511) // 512 + 1
    image = BIOS_IMAGE
    return {
        "ok": ok,
        "rc": code,
        "duration_s": round(duration, 2),
        "kernel_sectors": sectors,
        "kernel_sector_limit": KERNEL_SECTOR_LIMIT,
        "kernel_sector_ok": sectors is not None and sectors <= KERNEL_SECTOR_LIMIT,
        "image": str(image),
        "image_sha256": sha256_file(image) if image.is_file() else None,
        "image_size": image.stat().st_size if image.is_file() else None,
        "log": str(OUT / "build.log"),
    }


def run_pack():
    duration, code, output = _run([sys.executable, "tools/fsos.py", "pack", "--uefi", "--vmdk"],
                                  cwd=REPO, timeout=900)
    (OUT / "pack-uefi.log").write_text(output, encoding="utf-8")
    return code == 0


def run_verify(firmware):
    if firmware == "bios":
        args = [sys.executable, "tools/fsos.py", "verify", "--timeout", "30", "--no-gdb"]
        timeout = 180
    else:
        args = [sys.executable, "tools/fsos.py", "verify", "output/uefi_disk.img",
                "--firmware", "uefi", "--resolution", "1920x1080",
                "--display-device", "std", "--vgamem-mb", "32",
                "--settle", "8", "--timeout", "60", "--no-gdb"]
        timeout = 240
    duration, code, output = _run(args, cwd=REPO, timeout=timeout)
    log = OUT / ("verify-%s.log" % firmware)
    log.write_text(output, encoding="utf-8")
    report_path = None
    disp = ""
    match = re.search(r"\[verify\] display report: (.+)", output)
    if match:
        report_path = match.group(1).strip()
        try:
            data = json.loads(pathlib.Path(report_path).read_text(encoding="utf-8"))
            serial = pathlib.Path(data["serial"])
            text = serial.read_text(encoding="utf-8", errors="replace")
            disp = next((line for line in text.splitlines()
                         if line.startswith("[disp] path=")), "")
        except (OSError, KeyError, ValueError):
            disp = ""
    return {
        "ok": code == 0 and "FSOS_BOOT_OK" in output,
        "rc": code,
        "duration_s": round(duration, 2),
        "disp": disp,
        "report": report_path,
        "log": str(log),
    }


def run_tests():
    duration, code, output = _run(
        [sys.executable, "-m", "unittest", "discover", "-p", "test_*.py"],
        cwd=REPO / "tools" / "tests", timeout=2400)
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "full-baseline.log").write_text(output, encoding="utf-8")
    match = re.search(r"Ran (\d+) tests in ([\d.]+)s", output)
    total = int(match.group(1)) if match else 0
    failures = int(re.search(r"failures=(\d+)", output).group(1)) if "failures=" in output else 0
    errors = int(re.search(r"errors=(\d+)", output).group(1)) if "errors=" in output else 0
    skipped = int(re.search(r"skipped=(\d+)", output).group(1)) if "skipped=" in output else 0
    failed_cases = re.findall(r"^(?:FAIL|ERROR): (\S+ \(.+?\))", output, re.M)
    fail = failures + errors
    return {
        "total": total,
        "pass": total - fail - skipped,
        "fail": fail,
        "skip": skipped,
        "failed_cases": failed_cases,
        "duration_s": round(duration, 2),
        "log": str(OUT / "full-baseline.log"),
        "rc": code,
    }


def write_conflict(record):
    lines = [
        "# M0-T1 基线口径冲突报告",
        "",
        "> 结论：**以本次现场实测为准**；历史数字不得复用。",
        "",
        "## 三套历史数字",
        "",
        "| 口径 | total | pass | fail | skip | 来源 | 差异原因 |",
        "| --- | --- | --- | --- | --- | --- | --- |",
        "| 879/854 | 879 | 854 | 24 | 1 | 早期批次文档记录 | 当时测试文件更少，未包含 display/parity 批次新增用例 |",
        "| 914/889 | 914 | 889 | 24 | 1 | display_ux_overhaul P0.1 前基线 | 新增 3 项几何探针后为 917/892 |",
        "| 1025/1000 | 1025 | 1000 | 24 | 1 | display_ux_overhaul P2 收尾（`build/gates/P2/full-p2b.log`） | P0~P2 新增 108 项用例；本轮再新增 parity 基线契约测试 |",
        "",
        "## 本次实测（冻结值）",
        "",
        "| 指标 | 值 |",
        "| --- | --- |",
        "| total | %d |" % record["total"],
        "| pass | %d |" % record["pass"],
        "| fail | %d |" % record["fail"],
        "| skip | %d |" % record["skip"],
        "| duration_s | %s |" % record["duration_s"],
        "| build_ok | %s |" % record["build_ok"],
        "| boot_ok | %s |" % record["boot_ok"],
        "| worktree_clean | %s |" % record["worktree"]["clean"],
        "| HEAD | `%s` |" % record["worktree"]["commit"],
        "",
        "## 失败集合",
        "",
    ]
    for case in record["failed_cases"]:
        lines.append("- `%s`" % case)
    if not record["failed_cases"]:
        lines.append("- （无）")
    lines += [
        "",
        "## 冻结规则",
        "",
        "- 后续所有“基线不降”只与 `baseline-frozen.json` 比较。",
        "- 工作树不干净（%d 项改动）时未执行 `git stash` / `git clean`，差异已写入 `worktree.sample`。" % record["worktree"]["status_count"],
        "- 出现 `test_dock_*` 之外的失败时，后续任务 BLOCKED，需用户决定修复或登记豁免。",
        "",
    ]
    (OUT / "baseline-conflict.md").write_text("\n".join(lines), encoding="utf-8")


def freeze(skip_tests=False):
    OUT.mkdir(parents=True, exist_ok=True)
    worktree = collect_worktree()
    toolchain = collect_toolchain()
    build = run_build()
    packed = None
    if not UEFI_DISK.is_file():
        packed = run_pack()
    bios = run_verify("bios")
    uefi = run_verify("uefi")
    tests = ({"total": 0, "pass": 0, "fail": 0, "skip": 0, "failed_cases": [],
              "duration_s": 0, "log": None, "rc": 0}
             if skip_tests else run_tests())

    record = {
        "commit": worktree["commit"],
        "timestamp": datetime.datetime.now().isoformat(timespec="seconds"),
        "host": "%s/%s" % (sys.platform, "x86_64"),
        "total": tests["total"],
        "pass": tests["pass"],
        "fail": tests["fail"],
        "skip": tests["skip"],
        "failed_cases": tests["failed_cases"],
        "duration_s": tests["duration_s"],
        "build_ok": build["ok"],
        "boot_ok": bios["ok"] and uefi["ok"],
        "toolchain": toolchain,
        "worktree": worktree,
        "build": build,
        "boot": {"bios": bios, "uefi": uefi},
        "pack_ok": packed,
        "commands": {
            "build": "python first/tools/fsos.py build",
            "verify_bios": "python first/tools/fsos.py verify --timeout 30 --no-gdb",
            "verify_uefi": "python first/tools/fsos.py verify output/uefi_disk.img "
                           "--firmware uefi --resolution 1920x1080 --display-device std "
                           "--vgamem-mb 32 --settle 8 --timeout 60 --no-gdb",
            "tests": "python -m unittest discover -p \"test_*.py\" (cwd=first/tools/tests)",
        },
        "logs": {
            "build": build["log"], "verify_bios": bios["log"],
            "verify_uefi": uefi["log"], "tests": tests["log"],
        },
    }
    payload = json.dumps(record, sort_keys=True, ensure_ascii=False).encode("utf-8")
    record["sha256"] = hashlib.sha256(payload).hexdigest()
    path = OUT / "baseline-frozen.json"
    path.write_text(json.dumps(record, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    write_conflict(record)
    write_sha256(path)
    return record


def main(argv=None):
    import argparse
    parser = argparse.ArgumentParser(description="M0-T1 真基线复核与冻结")
    parser.add_argument("--skip-tests", action="store_true",
                        help="仅调试用；正式冻结必须跑全量测试")
    args = parser.parse_args(argv)
    record = freeze(skip_tests=args.skip_tests)
    unknown = [case for case in record["failed_cases"] if not is_known_failure(case)]
    print(json.dumps({k: record[k] for k in
                      ("total", "pass", "fail", "skip", "duration_s",
                       "build_ok", "boot_ok")}, ensure_ascii=False))
    print("[parity-baseline] worktree_clean=%s status_count=%d"
          % (record["worktree"]["clean"], record["worktree"]["status_count"]))
    print("[parity-baseline] kernel_sectors=%s (limit %d, ok=%s)"
          % (record["build"]["kernel_sectors"], KERNEL_SECTOR_LIMIT,
             record["build"]["kernel_sector_ok"]))
    print("[parity-baseline] bios=%s uefi=%s" % (record["boot"]["bios"]["ok"],
                                                 record["boot"]["uefi"]["ok"]))
    for entry in ("bios", "uefi"):
        print("[parity-baseline] %s disp: %s" % (entry, record["boot"][entry]["disp"]))
    print("[parity-baseline] frozen: %s" % (OUT / "baseline-frozen.json"))
    if not counts_consistent(record):
        print("[parity-baseline] FAIL: pass+fail+skip != total")
        return 1
    if unknown:
        print("[parity-baseline] BLOCKED: unknown failures: " + ", ".join(unknown))
        return 3
    if not (record["build_ok"] and record["boot_ok"]):
        print("[parity-baseline] BLOCKED: build/boot failed")
        return 3
    print("[parity-baseline] PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
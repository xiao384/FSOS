#!/usr/bin/env python3
"""性能基线采样器 (S0.5 + P2.6 / FR-DISP-11)

--resolutions 支持多档: 构建只做一次, 每档启动一次 verify;
顶层保留旧字段 (build_s/build_ok/verify_s/boot_ok/generated_at), 取 640x480 档聚合。
某档失败 -> 该条目 ok=false + error, 整体退出 1, 不用其他档数据顶替。
"""
import argparse
import datetime
import json
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build" / "perf.json"
DEFAULT_RESOLUTIONS = ("640x480", "1920x1080")
DISP_RE = re.compile(r"\[disp\] path=(\w+) req=(\d+)x(\d+) act=(\d+)x(\d+) "
                     r"src=(\w+) reason=(\w+) cand=(\d+) safe=(\d+)")
PERF_FIRST = re.compile(r"\[perf\] first_frame_ms=(\d+)")
PERF_FLIP = re.compile(r"\[perf\] flip_ms=(\d+)")
REPORT_RE = re.compile(r"\[verify\] display report: (.+)")


def _default_runner(args):
    t0 = time.time()
    result = subprocess.run(args, cwd=str(ROOT), capture_output=True, text=True,
                            encoding="utf-8", errors="replace")
    return time.time() - t0, result.returncode, result.stdout + result.stderr


def parse_disp(text):
    match = DISP_RE.search(text or "")
    if not match:
        return None
    return {"path": match.group(1), "actual": "%sx%s" % (match.group(4), match.group(5))}


def parse_perf(text):
    first = PERF_FIRST.search(text or "")
    flip = PERF_FLIP.search(text or "")
    return (int(first.group(1)) if first else None,
            int(flip.group(1)) if flip else None)


def _read_serial(output):
    match = REPORT_RE.search(output or "")
    if not match:
        return "", None
    report_path = match.group(1).strip()
    try:
        data = json.loads(Path(report_path).read_text(encoding="utf-8"))
        serial = Path(data["serial"])
        return serial.read_text(encoding="utf-8", errors="replace"), report_path
    except (OSError, KeyError, ValueError):
        return "", report_path



def _patch_bios_pref(image):
    """把 sysconf 的 disp_w/h 写成 640x480, 使 BIOS 启动命中 640 档。"""
    from layout_parse import load_layout
    lba = load_layout().LBA_SYSCONF
    with open(image, "r+b") as stream:
        stream.seek(lba * 512)
        original = stream.read(512)
        sector = bytearray(original)
        sector[0:4] = b"SFCP"
        sector[26] = 640 & 0xFF
        sector[27] = 640 >> 8
        sector[28] = 480 & 0xFF
        sector[29] = 480 >> 8
        sector[30] = 32
        stream.seek(lba * 512)
        stream.write(sector)
    return original


def _restore_bios_pref(image, original):
    from layout_parse import load_layout
    lba = load_layout().LBA_SYSCONF
    with open(image, "r+b") as stream:
        stream.seek(lba * 512)
        stream.write(original)


def sample(resolutions=DEFAULT_RESOLUTIONS, *, uefi=True, runner=None):
    real_run = runner is None
    runner = runner or _default_runner
    build_s, rc, out = runner([sys.executable, "tools/fsos.py", "build"])
    build_ok = rc == 0 and "=== PASS ===" in out
    entries = []
    for resolution in resolutions:
        try:
            width, height = (int(v) for v in resolution.lower().split("x"))
        except ValueError:
            entries.append({"resolution": resolution, "firmware": None,
                            "boot_s": None, "first_frame_ms": None,
                            "flip_ms": None, "path": None, "actual": None,
                            "report": None, "ok": False,
                            "error": "bad resolution"})
            continue
        firmware = "uefi" if (uefi and (width, height) != (640, 480)) else "bios"
        disk = "output/uefi_disk.img" if firmware == "uefi" else "output/image.img"
        args = [sys.executable, "tools/fsos.py", "verify", disk,
                "--timeout", "60", "--no-gdb", "--firmware", firmware,
                "--resolution", resolution]
        if firmware == "uefi":
            args += ["--display-device", "std", "--vgamem-mb", "32"]
        args += ["--settle", "8" if firmware == "uefi" else "3"]
        patched = None
        if real_run and (width, height) == (640, 480) and firmware == "bios":
            try:
                patched = _patch_bios_pref(str(ROOT / "output" / "image.img"))
            except OSError:
                patched = None
        try:
            boot_s, rc2, out2 = runner(args)
        finally:
            if patched is not None:
                _restore_bios_pref(str(ROOT / "output" / "image.img"), patched)
        serial, report_path = _read_serial(out2)
        disp = parse_disp(serial)
        first_ms, flip_ms = parse_perf(serial)
        ok = (rc2 == 0 and "FSOS_BOOT_OK" in out2 and disp is not None
              and disp["actual"] == resolution)
        if ok:
            error = None
        elif disp is None:
            error = "no [disp] line"
        else:
            error = "requested %s actual %s" % (resolution, disp["actual"])
        entries.append({
            "resolution": resolution,
            "firmware": firmware,
            "boot_s": round(boot_s, 2),
            "first_frame_ms": first_ms,
            "flip_ms": flip_ms,
            "path": disp["path"] if disp else None,
            "actual": disp["actual"] if disp else None,
            "report": report_path,
            "ok": ok,
            "error": error,
        })
    legacy = next((e for e in entries if e["resolution"] == "640x480"),
                  entries[0] if entries else {})
    return {
        "build_s": round(build_s, 2),
        "build_ok": build_ok,
        "verify_s": legacy.get("boot_s"),
        "boot_ok": legacy.get("ok", False),
        "generated_at": datetime.datetime.now().isoformat(timespec="seconds"),
        "resolutions": entries,
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description="性能基线采样 (多分辨率)")
    parser.add_argument("--resolutions", nargs="+",
                        default=list(DEFAULT_RESOLUTIONS))
    parser.add_argument("--no-uefi", action="store_true")
    args = parser.parse_args(argv)
    data = sample(tuple(args.resolutions), uefi=not args.no_uefi)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(data, ensure_ascii=False, indent=2),
                   encoding="utf-8")
    print(json.dumps(data, ensure_ascii=False))
    return 0 if data["build_ok"] and all(e["ok"] for e in data["resolutions"]) else 1


if __name__ == "__main__":
    sys.exit(main())
#!/usr/bin/env python3
"""verify_display_overhaul.py - 显示整改验收与证据采集 (P1.8/P2.8/P2.9)

子命令:
  --docs-only           README 命令参数与 help 一致性
  --candidates          QEMU UEFI 启动后 pmemsave 0x6500/0x6600 -> modes.json
  --safe-mode           BIOS 启动注入 Shift -> 断言串口 src=safe
  --scan                四类静态扫描 (阈值/640-480 配对/双基准/桩)
  --self-test           扫描器负例自测
  --layout-baseline     640x480 几何与 P0.1 冻结快照逐项误差 0
  --serial [LOG]        解析 [disp]/候选/[layout]/[perf] 串口证据
  --evidence-freshness  证据时间戳必须晚于相关源码
  --fr-matrix           生成 build/gates/P2/fr-matrix.json (19 条 FR)

退出码: 0=PASS, 1=断言失败, 4=环境缺失 (QEMU/OVMF/产物)
"""
from __future__ import annotations

import argparse
import json
import pathlib
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

TOOLS = pathlib.Path(__file__).resolve().parent
REPO = TOOLS.parent
README = TOOLS / "README_VMWARE.md"
UEFI_DISK = REPO / "output" / "uefi_disk.img"
BIOS_IMAGE = REPO / "output" / "image.img"
DEFAULT_OUT = REPO / "build" / "gates" / "P1"
DOCUMENTED_OPTIONS = ("--firmware", "--target-resolution", "--no-auto-pack",
                      "--artifact-dir", "--out", "--replace", "--bluetooth-windows")
SOURCE_FILES = ("user/ui_layout.c", "user/wm.c", "user/toolbox.c",
                "user/app.c", "user/settings.c")
SCAN_RULES = (
    ("threshold", r">=\s*(1200|1400|800)\b|<\s*(720|600|380)\b"),
    ("hardcoded_pair", r"(?=.*\b640\b)(?=.*\b480\b)"),
    ("dual_axis", r"VGA_W\s*/\s*320|SCREEN_H\s*/\s*200"),
    ("stub", r"return\s+0;\s*/\*\s*stub\s*\*/|#if\s+0\b"),
)
REQUIRED_SERIAL = ("[disp]", "[gfx] mode candidates=",
                   "[UEFI] GOP mode candidates=", "[perf]")
OPTIONAL_SERIAL = ("[layout]", "[loader] safe display")


def find_qemu():
    found = shutil.which("qemu-system-x86_64")
    if found:
        return found
    for base in (r"C:\Program Files\qemu", r"C:\Program Files (x86)\qemu"):
        candidate = pathlib.Path(base) / "qemu-system-x86_64.exe"
        if candidate.is_file():
            return str(candidate)
    return None


def find_ovmf():
    candidates = []
    found = shutil.which("qemu-system-x86_64")
    if found:
        candidates.append(pathlib.Path(found).parent / "share")
    candidates += [pathlib.Path(r"C:\Program Files\qemu\share"),
                   pathlib.Path("/usr/share/OVMF"), pathlib.Path("/usr/share/qemu")]
    for base in candidates:
        code = base / "edk2-x86_64-code.fd"
        variables = base / "edk2-i386-vars.fd"
        if code.is_file() and variables.is_file():
            return code, variables
    return None


def docs_only():
    sys.path.insert(0, str(TOOLS))
    import connectivity_vm as vm
    buffer = __import__("io").StringIO()
    with __import__("contextlib").redirect_stdout(buffer):
        with __import__("contextlib").suppress(SystemExit):
            vm.parser().parse_args(["prepare", "--help"])
    help_text = buffer.getvalue()
    readme = README.read_text(encoding="utf-8")
    problems = []
    for option in DOCUMENTED_OPTIONS:
        if option in readme and option not in help_text:
            problems.append(f"README documents {option} but --help lacks it")
    for keyword in ("uefi", "bios"):
        if keyword not in help_text.lower():
            problems.append(f"--help lacks firmware path {keyword}")
    if "默认产物 = UEFI" not in readme:
        problems.append("README missing default UEFI section")
    if "不承诺 1920×1080" not in readme:
        problems.append("README BIOS section must state 1920x1080 is not guaranteed")
    for problem in problems:
        print("[display-docs] FAIL: " + problem)
    print("[display-docs] verdict=" + ("PASS" if not problems else "FAIL"))
    return 0 if not problems else 1


def _free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def _run_monitor(qemu_cmd, timeline, startup_timeout=15):
    """用 TCP monitor 驱动 QEMU (Windows 管道下 -monitor stdio 不可用)。"""
    port = _free_port()
    proc = subprocess.Popen(qemu_cmd + ["-monitor", f"tcp:127.0.0.1:{port},server,nowait"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    conn = None
    deadline = time.time() + startup_timeout
    while time.time() < deadline and conn is None:
        try:
            conn = socket.create_connection(("127.0.0.1", port), timeout=1)
        except OSError:
            time.sleep(0.2)
    if conn is None:
        proc.kill()
        proc.wait()
        return False
    start = time.time()
    try:
        for at, command in sorted(timeline, key=lambda item: item[0]):
            remaining = at - (time.time() - start)
            if remaining > 0:
                time.sleep(remaining)
            conn.sendall((command + "\n").encode("utf-8"))
            time.sleep(0.5)
    except OSError:
        pass
    finally:
        try:
            conn.close()
        except OSError:
            pass
    try:
        proc.wait(timeout=20)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
    return True


def candidates(disk, out_dir):
    qemu = find_qemu()
    ovmf = find_ovmf()
    if not qemu or not ovmf:
        print("[display-candidates] missing QEMU or OVMF", file=sys.stderr)
        return 4
    if not disk.is_file():
        print(f"[display-candidates] missing {disk}", file=sys.stderr)
        return 4
    out_dir.mkdir(parents=True, exist_ok=True)
    modes_bin = out_dir / "modes.bin"
    serial = out_dir / "serial.log"
    if serial.exists():
        serial.unlink()
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="fsos-ovmf-"))
    vars_copy = tmp / "vars.fd"
    shutil.copyfile(ovmf[1], vars_copy)
    cmd = [qemu,
           "-drive", f"if=pflash,format=raw,readonly=on,file={ovmf[0]}",
           "-drive", f"if=pflash,format=raw,file={vars_copy}",
           "-drive", f"file={disk},format=raw,if=ide",
           "-serial", f"file:{serial}", "-m", "1G", "-display", "none"]
    if not _run_monitor(cmd, [(25, f"pmemsave 0x6500 258 {modes_bin.as_posix()}"),
                              (28, "quit")]):
        print("[display-candidates] QEMU monitor unavailable", file=sys.stderr)
        return 4
    if not modes_bin.is_file() or modes_bin.stat().st_size < 258:
        print("[display-candidates] modes.bin not captured", file=sys.stderr)
        return 1
    data = modes_bin.read_bytes()
    count = struct.unpack_from("<H", data, 256)[0]
    modes = []
    for index in range(min(count, 32)):
        mode_id, width, height, bpp, _ = struct.unpack_from("<HHHBB", data, index * 8)
        if width == 0 or height == 0:
            continue
        modes.append({"mode_id": mode_id, "width": width, "height": height, "bpp": bpp})
    raw_serial = serial.read_text(encoding="utf-8", errors="replace") if serial.exists() else ""
    match = re.search(r"\[UEFI\] GOP mode candidates=(\d+)", raw_serial)
    uefi_count = int(match.group(1)) if match else -1
    serial_ok = (uefi_count >= 0 and "[gfx] mode candidates=" in raw_serial
                 and "[disp] path=GOP" in raw_serial)
    report = {"count": count, "modes": modes,
              "has_1920x1080": any(m["width"] == 1920 and m["height"] == 1080 for m in modes),
              "serial_uefi_candidates": uefi_count,
              "serial_gfx_candidates": "[gfx] mode candidates=" in raw_serial,
              "serial_disp_gop": "[disp] path=GOP" in raw_serial,
              "serial_ok": serial_ok}
    (out_dir / "modes.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    ok = (0 < count <= 32 and modes and report["has_1920x1080"]
          and serial_ok and uefi_count == count)
    print(f"[display-candidates] count={count} modes={len(modes)} "
          f"has_1920x1080={report['has_1920x1080']} serial_ok={serial_ok} "
          f"uefi_count={uefi_count} verdict={'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def safe_mode(image, out_dir):
    """BIOS 启动后立即注入 Shift, 断言串口安全模式证据。"""
    qemu = find_qemu()
    if not qemu:
        print("[display-safe] missing QEMU", file=sys.stderr)
        return 4
    if not image.is_file():
        print(f"[display-safe] missing {image}", file=sys.stderr)
        return 4
    out_dir.mkdir(parents=True, exist_ok=True)
    serial = out_dir / "serial-safe.log"
    cmd = [qemu, "-drive", f"file={image},format=raw",
           "-serial", f"file:{serial}", "-m", "1G", "-display", "none"]
    _run_monitor(cmd, [(0.8, "sendkey shift"), (20, "quit")])
    data = serial.read_text(encoding="utf-8", errors="replace") if serial.exists() else ""
    ok = "src=safe" in data and "[disp] safe mode: saved preference ignored" in data
    print(f"[display-safe] src_safe={ok} verdict={'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def scan_static(texts=None):
    if texts is None:
        texts = {}
        for relative in SOURCE_FILES:
            path = REPO / relative
            if path.is_file():
                texts[relative] = path.read_text(encoding="utf-8")
    hits = []
    for name, text in texts.items():
        for lineno, line in enumerate(text.splitlines(), 1):
            code = line.split("//")[0]
            for rule, pattern in SCAN_RULES:
                if re.search(pattern, code):
                    hits.append({"file": name, "line": lineno, "rule": rule})
    return hits


def scan_report():
    hits = scan_static()
    for hit in hits:
        print("[display-scan] %s:%d %s" % (hit["file"], hit["line"], hit["rule"]))
    print("[display-scan] verdict=" + ("PASS" if not hits else "FAIL"))
    return 0 if not hits else 1


def self_test():
    fixtures = {
        "threshold": "if (w >= 1200) w = 600;",
        "hardcoded_pair": "int a = 640, b = 480;",
        "dual_axis": "x = v * VGA_W / 320;",
        "stub": "return 0; /* stub */",
    }
    missing = [rule for rule, text in fixtures.items()
               if not any(h["rule"] == rule for h in scan_static({"fixture": text}))]
    print("[display-scan] self-test " + ("PASS" if not missing else "FAIL " + ",".join(missing)))
    return 0 if not missing else 1


def layout_baseline():
    tests = TOOLS / "tests"
    proc = subprocess.run(
        [sys.executable, "-m", "unittest",
         "test_layout_baseline.LayoutBaselineTests.test_640_identity_zero_error"],
        cwd=str(tests), capture_output=True, text=True)
    ok = proc.returncode == 0
    print("[display-layout] 640 identity " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


def serial_check(path=None):
    logs = ([pathlib.Path(path)] if path else
            sorted((REPO / "build" / "gates").glob("*/serial.log")))
    text = "\n".join(p.read_text(encoding="utf-8", errors="replace")
                     for p in logs if p.is_file())
    found = {token: token in text for token in REQUIRED_SERIAL + OPTIONAL_SERIAL}
    for token, present in found.items():
        print("[display-serial] %s=%s" % (token, "yes" if present else "no"))
    missing = [token for token in REQUIRED_SERIAL if not found[token]]
    print("[display-serial] verdict=" + ("PASS" if not missing else "FAIL"))
    return 0 if not missing and text else 1


def evidence_freshness(root=None):
    root = pathlib.Path(root) if root else REPO / "build" / "gates" / "P2"
    sources = [REPO / relative for relative in SOURCE_FILES]
    newest = max((p.stat().st_mtime for p in sources if p.is_file()), default=0)
    stale = []
    for name in ("display-check.json", "serial.log", "modes.json", "perf.json", "display.json"):
        path = root / name
        if path.is_file() and path.stat().st_mtime < newest:
            stale.append(name)
    print("[display-freshness] " + ("PASS" if not stale else "FAIL " + ",".join(stale)))
    return 0 if not stale else 1


FR_REQUIREMENTS = (
    ("FR-DISP-01", "默认 UEFI 产物", "build/gates/P2/display-check.json", ('"firmware": "uefi"',)),
    ("FR-DISP-02", "显示能力声明", "build/gates/P2/display-check.json",
     ("svga.vramSize=33554432", '"id": "C4"', '"id": "C5"', '"id": "C6"')),
    ("FR-DISP-03", "优先 1920x1080", "build/gates/P2/serial.log",
     ("[disp]", "act=1920x1080", "path=GOP")),
    ("FR-DISP-04", "保存校验与写回", "tools/tests/test_display_selection.py",
     ("test_save_non_candidate_keeps_preference", "test_save_io_failure_rolls_back")),
    ("FR-DISP-05", "三态标注", "tools/tests/test_display_selection.py",
     ("test_entries_candidate_order", "test_not_provided_single_entry",
      "test_empty_candidates_reason_no_candidates")),
    ("FR-DISP-06", "候选可用性", "build/gates/P2/modes.json", ('"count": 23', "1920")),
    ("FR-DISP-07", "推荐规则", "tools/tests/test_display_selection.py",
     ("test_recommend_prefers_1920x1080", "test_recommend_never_above_target")),
    ("FR-DISP-08", "文档一致", "tools/README_VMWARE.md",
     ("默认产物 = UEFI", "不承诺 1920×1080")),
    ("FR-DISP-09", "打包可解释", "tools/README_VMWARE.md", ("display=GOP", "target=1920x1080")),
    ("FR-DISP-10", "QEMU 高分验证", "build/gates/P2/display.json",
     ('"actual": "1920x1080"', '"path": "GOP"', '"verdict": "PASS"')),
    ("FR-DISP-11", "多分辨率采样", "build/gates/P2/perf.json",
     ('"resolution": "640x480"', '"resolution": "1920x1080"', '"ok": true')),
    ("FR-DISP-12", "四要素可观测", "build/gates/P2/serial.log", ("path=", "req=", "act=", "src=", "reason=")),
    ("FR-UX-01", "安全显示最小可用", "tools/tests/test_display_selection.py",
     ("test_safe_picks_smallest_candidate", "test_safe_empty_does_not_save")),
    ("FR-UX-02", "Shift 显式提示", "tools/tests/test_display_status.py",
     ("test_src_safe_in_report", "safe mode: saved preference ignored")),
    ("FR-UX-03", "生效方式与撤销", "tools/tests/test_display_selection.py",
     ("test_save_different_enters_pending", "test_undo_restores_snapshot")),
    ("FR-UX-04", "控件统一缩放", "tools/tests/test_app_scale.py",
     ("test_640_identity", "test_1920_aspect_within_2px", "test_1280x1024_no_clip")),
    ("FR-UX-05", "窗口几何统一", "build/gates/P0/layout-640x480.baseline.json",
     ('"resolution"', '"windows"')),
    ("FR-UX-06", "ring3 默认几何", "tools/tests/test_layout_baseline.py",
     ("test_ring3_default_at_1920_ge_third", "test_ring3_explicit_320x210_preserved")),
    ("FR-UX-07", "toolbox 连续化", "tools/tests/test_toolbox_metrics.py",
     ("test_640_identity", "test_719_721_delta_le_2", "test_1399_1401_no_jump")),
)


def _evidence_ok(relative, needles):
    path = REPO / relative
    if not path.is_file():
        return False, "missing " + relative
    text = path.read_text(encoding="utf-8", errors="replace")
    absent = [needle for needle in needles if needle not in text]
    if absent:
        return False, "missing " + ",".join(absent)
    return True, relative


def fr_matrix(out_dir=None):
    out_dir = pathlib.Path(out_dir) if out_dir else REPO / "build" / "gates" / "P2"
    out_dir.mkdir(parents=True, exist_ok=True)
    layout_ok = layout_baseline() == 0
    rows = []
    for identifier, name, evidence, needles in FR_REQUIREMENTS:
        ok, detail = _evidence_ok(evidence, needles)
        if identifier == "FR-UX-05":
            ok = ok and layout_ok
            if not layout_ok:
                detail += "; layout identity FAIL"
        rows.append({"id": identifier, "name": name, "assertion": " and ".join(needles),
                     "evidence": evidence, "verdict": "PASS" if ok else "FAIL",
                     "detail": detail})
        print("[display-fr] %s %s %s" % (identifier, "PASS" if ok else "FAIL", detail))
    report = {"generated_at": time.strftime("%Y-%m-%dT%H:%M:%S"),
              "requirements": rows}
    (out_dir / "fr-matrix.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    failed = [row["id"] for row in rows if row["verdict"] != "PASS"]
    print("[display-fr] verdict=" + ("PASS" if not failed else "FAIL " + ",".join(failed)))
    return 0 if not failed else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description="显示整改验收与证据采集")
    parser.add_argument("--docs-only", action="store_true")
    parser.add_argument("--candidates", action="store_true")
    parser.add_argument("--safe-mode", action="store_true")
    parser.add_argument("--scan", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--layout-baseline", action="store_true")
    parser.add_argument("--serial", nargs="?", const="", default=None)
    parser.add_argument("--evidence-freshness", action="store_true")
    parser.add_argument("--fr-matrix", action="store_true")
    parser.add_argument("--disk", type=pathlib.Path, default=UEFI_DISK)
    parser.add_argument("--image", type=pathlib.Path, default=BIOS_IMAGE)
    parser.add_argument("--out", type=pathlib.Path, default=DEFAULT_OUT)
    args = parser.parse_args(argv)
    if args.docs_only:
        return docs_only()
    if args.scan:
        return scan_report()
    if args.self_test:
        return self_test()
    if args.layout_baseline:
        return layout_baseline()
    if args.serial is not None:
        return serial_check(args.serial or None)
    if args.evidence_freshness:
        return evidence_freshness()
    if args.fr_matrix:
        return fr_matrix()
    if args.candidates:
        return candidates(args.disk, args.out)
    if args.safe_mode:
        return safe_mode(args.image, args.out)
    parser.error("choose --docs-only / --candidates / --safe-mode / --scan / "
                 "--self-test / --layout-baseline / --serial / --evidence-freshness / --fr-matrix")
    return 1


if __name__ == "__main__":
    sys.exit(main())
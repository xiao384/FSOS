#!/usr/bin/env python3
"""vmware_display_check.py - VMware 测试包显示能力自检 (display_ux_overhaul P0.2 / G-D1)

校验一份 VMX 是否声明了能真正跑起目标分辨率 (默认 1920x1080) 的显示能力:

  C1 VMX 可解析     (UTF-8 BOM / 引号 / 空白容忍, 重复键拒绝)
  C2 固件一致       (efi / bios, 与包的产物形态匹配)
  C3 产物匹配       (efi: uefi_disk.img 有 GPT 头与 BOOTX64.EFI; bios: 镜像有 55AA)
  C4 显存充足       (16MB <= svga.vramSize <= 512MB 且 >= W*H*4*2)
  C5 最大宽度       (1920 <= svga.maxWidth <= 4096 且 >= W)
  C6 最大高度       (1080 <= svga.maxHeight <= 2160 且 >= H)
  C7 定位键真实     (ide0:0.fileName 存在且指向非空文件)

退出码: 0 = PASS, 1 = 校验失败, 4 = 产物缺失/不可读
摘要行 (供门禁 grep):
  [vmware] firmware=uefi display=gop target=1920x1080 vram=33554432 max=1920x1080 verdict=PASS
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

VRAM_MIN = 16 * 1024 * 1024
VRAM_MAX = 512 * 1024 * 1024
MAX_WIDTH_MIN = 1920
MAX_WIDTH_MAX = 4096
MAX_HEIGHT_MIN = 1080
MAX_HEIGHT_MAX = 2160
DEFAULT_TARGET = (1920, 1080)
VMX_DISK_KEY = "ide0:0.fileName"


class VmxError(ValueError):
    """VMX 文本不可解析 (格式错误 / 重复键 / 非法行)。"""


def parse_vmx_text(text):
    """解析 VMX 键值文本。容忍 BOM、引号、行尾空白; 拒绝重复键。"""
    if text.startswith("\ufeff"):
        text = text[1:]
    config = {}
    for lineno, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if "=" not in line:
            raise VmxError(f"line {lineno}: missing '=': {raw!r}")
        key, value = line.split("=", 1)
        key, value = key.strip(), value.strip()
        if not key:
            raise VmxError(f"line {lineno}: empty key")
        if len(value) >= 2 and value[0] == value[-1] == '"':
            value = value[1:-1]
        if key in config:
            raise VmxError(f"line {lineno}: duplicate key {key!r}")
        config[key] = value
    if not config:
        raise VmxError("empty VMX")
    return config


def parse_vmx(path):
    path = Path(path)
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise VmxError(f"cannot read {path}: {exc}") from exc
    try:
        text = data.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise VmxError(f"{path} is not UTF-8: {exc}") from exc
    return parse_vmx_text(text)


def parse_target(value):
    if isinstance(value, (tuple, list)) and len(value) == 2:
        return int(value[0]), int(value[1])
    match = re.fullmatch(r"\s*(\d+)\s*[xX]\s*(\d+)\s*", str(value))
    if not match:
        raise ValueError(f"target must be WxH, got {value!r}")
    return int(match.group(1)), int(match.group(2))


def _int_key(config, key, report, check_id):
    raw = config.get(key)
    if raw is None:
        report["checks"].append({"id": check_id, "ok": False,
                                 "detail": f"missing {key}; suggested value required"})
        return None
    try:
        return int(raw)
    except ValueError:
        report["checks"].append({"id": check_id, "ok": False,
                                 "detail": f"{key}={raw!r} is not an integer"})
        return None


def _read_head(path, size):
    with path.open("rb") as stream:
        return stream.read(size)


def _contains(path, needle, limit=256 * 1024 * 1024, chunk=1024 * 1024):
    """流式扫描 (真实 uefi_disk.img 为 4GB, 不能整体读入内存)。"""
    with path.open("rb") as stream:
        remaining = limit
        tail = b""
        while remaining > 0:
            data = stream.read(min(chunk, remaining))
            if not data:
                break
            if needle in tail + data:
                return True
            tail = (tail + data)[-(len(needle) - 1):] if len(needle) > 1 else b""
            remaining -= len(data)
    return False


def check(vmx_path, *, firmware=None, target=DEFAULT_TARGET, artifact_dir=None):
    """执行 C1~C7, 返回报告 dict (含 checks[] 与 verdict)。"""
    width, height = parse_target(target)
    vmx_path = Path(vmx_path)
    artifact_dir = Path(artifact_dir) if artifact_dir else vmx_path.parent
    report = {"firmware": None, "target": f"{width}x{height}", "vram": None,
              "max": None, "checks": [], "verdict": "FAIL",
              "missing_artifact": None}

    # C1 可解析
    try:
        config = parse_vmx(vmx_path)
    except VmxError as exc:
        report["checks"].append({"id": "C1", "ok": False, "detail": str(exc)})
        return report
    report["checks"].append({"id": "C1", "ok": True,
                             "detail": f"parsed {len(config)} keys from {vmx_path.name}"})

    # C2 固件一致
    raw_firmware = config.get("firmware", "bios").strip().lower()
    actual = "uefi" if raw_firmware == "efi" else raw_firmware
    report["firmware"] = actual
    expected = firmware.strip().lower() if firmware else actual
    c2_ok = actual in ("uefi", "bios") and actual == expected
    report["checks"].append({
        "id": "C2", "ok": c2_ok,
        "detail": f"firmware={actual} expected={expected}"})

    # C4 显存
    vram = _int_key(config, "svga.vramSize", report, "C4")
    need = width * height * 4 * 2
    if vram is not None:
        report["vram"] = vram
        c4_ok = VRAM_MIN <= vram <= VRAM_MAX and vram >= need
        report["checks"].append({
            "id": "C4", "ok": c4_ok,
            "detail": (f"svga.vramSize={vram} needs >= {need} "
                       f"(range {VRAM_MIN}..{VRAM_MAX}); suggested {max(need, 33554432)}")})

    # C5/C6 最大分辨率
    max_w = _int_key(config, "svga.maxWidth", report, "C5")
    max_h = _int_key(config, "svga.maxHeight", report, "C6")
    if max_w is not None:
        c5_ok = MAX_WIDTH_MIN <= max_w <= MAX_WIDTH_MAX and max_w >= width
        report["checks"].append({
            "id": "C5", "ok": c5_ok,
            "detail": (f"svga.maxWidth={max_w} needs >= {width} "
                       f"(range {MAX_WIDTH_MIN}..{MAX_WIDTH_MAX}); suggested 1920")})
    if max_h is not None:
        c6_ok = MAX_HEIGHT_MIN <= max_h <= MAX_HEIGHT_MAX and max_h >= height
        report["checks"].append({
            "id": "C6", "ok": c6_ok,
            "detail": (f"svga.maxHeight={max_h} needs >= {height} "
                       f"(range {MAX_HEIGHT_MIN}..{MAX_HEIGHT_MAX}); suggested 1080")})
    report["max"] = f"{max_w}x{max_h}" if max_w is not None and max_h is not None else None

    # C7 定位键与磁盘文件
    disk_name = config.get(VMX_DISK_KEY)
    if not disk_name:
        report["checks"].append({"id": "C7", "ok": False,
                                 "detail": f"missing {VMX_DISK_KEY}"})
    else:
        disk = Path(disk_name)
        if not disk.is_absolute():
            disk = vmx_path.parent / disk
        if not disk.is_file() or disk.stat().st_size == 0:
            report["checks"].append({"id": "C7", "ok": False,
                                     "detail": f"{VMX_DISK_KEY}={disk_name} not a real file"})
        else:
            report["checks"].append({"id": "C7", "ok": True,
                                     "detail": f"{disk_name} {disk.stat().st_size} bytes"})

    # C3 产物匹配
    if actual == "uefi":
        image = artifact_dir / "uefi_disk.img"
        if not image.is_file():
            report["missing_artifact"] = str(image)
            report["checks"].append({"id": "C3", "ok": False,
                                     "detail": f"missing {image}"})
        else:
            head = _read_head(image, 1024)
            gpt = len(head) >= 520 and head[512:520] == b"EFI PART"
            boot = _contains(image, b"BOOTX64 EFI")
            report["checks"].append({
                "id": "C3", "ok": gpt and boot,
                "detail": f"uefi_disk.img gpt={gpt} bootx64={boot}"})
    else:
        image = artifact_dir / "image.img"
        if not image.is_file():
            report["missing_artifact"] = str(image)
            report["checks"].append({"id": "C3", "ok": False,
                                     "detail": f"missing {image}"})
        else:
            head = _read_head(image, 512)
            signed = len(head) == 512 and head[510:512] == b"\x55\xaa"
            report["checks"].append({"id": "C3", "ok": signed,
                                     "detail": f"image.img 55AA={signed}"})

    order = {"C1": 1, "C2": 2, "C3": 3, "C4": 4, "C5": 5, "C6": 6, "C7": 7}
    report["checks"].sort(key=lambda c: order[c["id"]])
    failed = [c for c in report["checks"] if not c["ok"]]
    report["verdict"] = "FAIL" if failed or report["missing_artifact"] else "PASS"
    return report


def format_summary(report):
    """稳定摘要行: 固件/显示路径/目标/显存/最大分辨率/结论。"""
    display = "gop" if report["firmware"] == "uefi" else "vbe"
    return (f"[vmware] firmware={report['firmware']} display={display} "
            f"target={report['target']} vram={report['vram']} "
            f"max={report['max']} verdict={report['verdict']}")


def main(argv=None):
    parser = argparse.ArgumentParser(description="VMware 测试包显示能力自检")
    parser.add_argument("vmx", help="待校验的 VMX 路径")
    parser.add_argument("--firmware", choices=("uefi", "bios"),
                        help="期望固件; 省略则以 VMX 声明为准")
    parser.add_argument("--target", default="1920x1080", help="目标分辨率 WxH")
    parser.add_argument("--artifact-dir", help="产物目录 (默认 VMX 所在目录)")
    parser.add_argument("--json", action="store_true", help="输出 JSON 报告")
    args = parser.parse_args(argv)

    try:
        width, height = parse_target(args.target)
    except ValueError as exc:
        parser.error(str(exc))

    vmx = Path(args.vmx)
    if not vmx.is_file():
        print(f"[vmware] error: VMX not found: {vmx}", file=sys.stderr)
        return 4

    report = check(vmx, firmware=args.firmware, target=(width, height),
                   artifact_dir=args.artifact_dir)
    report["summary"] = format_summary(report)
    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        print(report["summary"])
    for item in report["checks"]:
        if not item["ok"]:
            print(f"  FAIL {item['id']}: {item['detail']}", file=sys.stderr)

    if report["missing_artifact"]:
        return 4
    return 0 if report["verdict"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
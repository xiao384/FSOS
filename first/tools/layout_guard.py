#!/usr/bin/env python3
"""layout_guard.py - M0-T3 构建期布局守卫。

原则: 既有 LBA 与 M0-T1 冻结值逐项相等；分区在安装时由 GPT 分配，
镜像内不新增绝对数据区 LBA（禁止 LBA_FS2_BASE）。
"""
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
LAYOUT_H = os.path.join(ROOT, "layout.h")

# M0-T1 冻结值（与 layout.h 当前值一致；改任何一项都必须显式复核）
BASELINE_LBAS = {
    "DISK_SECTORS": 8388608,
    "LBA_BOOT": 0,
    "LBA_LOADER": 1,
    "LBA_KERNEL": 9,
    "LBA_USER_SB": 7000,
    "LBA_USER_REC": 7001,
    "LBA_FS_DIR": 7040,
    "LBA_SYSCONF": 7020,
    "LBA_FS_DATA": 7060,
    "LBA_BIGBIN_HDR": 9300,
    "LBA_BIGBIN": 9312,
    "LBA_CHROME_MANIFEST": 30000,
    "LBA_CHROME_BLOB_BASE": 30200,
    "LBA_MOD_CINT": 4000000,
    "LBA_MOD_JVM": 6097152,
    "MOD_REGION_SECTORS": 2097152,
}

_DEFINE_RE = re.compile(r"^\s*#define\s+(\w+)\s+(\d+)(?:\s*//[^\n]*)?\s*$", re.MULTILINE)


def parse_defines(path=LAYOUT_H):
    with open(path, "r", encoding="utf-8") as stream:
        text = stream.read()
    return {m.group(1): int(m.group(2)) for m in _DEFINE_RE.finditer(text)}


def check_existing_lbas(path=LAYOUT_H):
    """返回 {name: (expected, actual)}；空 dict 表示零改动。"""
    values = parse_defines(path)
    return {name: (expected, values.get(name))
            for name, expected in BASELINE_LBAS.items()
            if values.get(name) != expected}


def check_partition_roles(path=LAYOUT_H):
    """返回缺失的分区角色/GUID 常量名列表。"""
    with open(path, "r", encoding="utf-8") as stream:
        text = stream.read()
    required = ("PART_ROLE_ESP", "PART_ROLE_SYSTEM", "PART_ROLE_DATA",
                "PART_ROLE_RECOVERY", "PART_GUID_ESP", "PART_GUID_SYSTEM",
                "PART_GUID_DATA", "PART_GUID_RECOVERY")
    return [name for name in required if name not in text]


def check_no_fs2_lba(path=LAYOUT_H):
    with open(path, "r", encoding="utf-8") as stream:
        return "LBA_FS2_BASE" not in stream.read()


def used_regions():
    """保守占用区间 (start, sectors)；含模块/Chrome/BIGBIN 预留。"""
    return [
        ("boot", 0, 1),
        ("loader", 1, 8),
        ("kernel", 9, 6991),
        ("user_sb", 7000, 1),
        ("user_rec", 7001, 1),
        ("sysconf", 7020, 4),
        ("fs_dir", 7040, 4),
        ("fs_data", 7060, 2048),
        ("bigbin_hdr", 9300, 12),
        ("bigbin", 9312, 2029),
        ("chrome", 30000, 4000000 - 30000),
        ("mod_cint", 4000000, 2097152),
        ("mod_jvm", 6097152, 2097152),
    ]


def free_ranges():
    """返回空闲区间 [{start, sectors, note}]（基于 used_regions 保守计算）。"""
    total = BASELINE_LBAS["DISK_SECTORS"]
    used = sorted(((start, start + sectors) for _, start, sectors in used_regions()))
    free = []
    cursor = 0
    for start, end in used:
        if start > cursor:
            free.append({"start": cursor, "sectors": start - cursor,
                         "lba_end": start - 1})
        cursor = max(cursor, end)
    if cursor < total:
        free.append({"start": cursor, "sectors": total - cursor,
                     "lba_end": total - 1})
    return free


def write_free_ranges(out_path):
    payload = {
        "generated_at": "2026-11-21",
        "source": "layout.h + M0-T1 frozen LBAs",
        "baseline": BASELINE_LBAS,
        "used": [{"note": note, "start": start, "sectors": sectors}
                 for note, start, sectors in used_regions()],
        "free": free_ranges(),
        "note": "分区由安装事务在目标盘按角色分配；本文件仅记录镜像内空闲区间",
    }
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as stream:
        json.dump(payload, stream, ensure_ascii=False, indent=2)
    return payload


def assert_build_layout(path=LAYOUT_H):
    diffs = check_existing_lbas(path)
    if diffs:
        details = ", ".join("%s: frozen=%s actual=%s" % (k, v[0], v[1])
                            for k, v in sorted(diffs.items()))
        raise RuntimeError("layout baseline drift: " + details)
    if not check_no_fs2_lba(path):
        raise RuntimeError("layout.h must not define LBA_FS2_BASE")
    missing = check_partition_roles(path)
    if missing:
        raise RuntimeError("layout.h missing partition roles: " + ",".join(missing))


if __name__ == "__main__":
    assert_build_layout()
    out = os.path.join(ROOT, "build", "gates", "M0", "layout-free-ranges.json")
    write_free_ranges(out)
    print("layout guard: PASS")
    print("free ranges:", json.dumps(free_ranges(), ensure_ascii=False))
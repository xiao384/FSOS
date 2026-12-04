"""Chrome 资产清单与构建期注入 (chrome_browser_complete T1.11).

把 assets/chrome/manifest.json 声明的本体与依赖 .so 注入镜像 FSCH 区,
供 Linuxulator 经 linux_blob (LBA 直读) 装载。

布局 (与 first/layout.h / kernel/core/linux_blob.c 一致):
  - 清单首扇区 @ LBA_CHROME_MANIFEST: "FSCH" + u32 count
  - 清单项 (每项 272 字节): name[256] + u64 size + u32 lba + u32 check
  - blob 数据 @ LBA_CHROME_BLOB_BASE 起连续区

缺失 (size=0 或文件不存在) 仅告警不阻断构建; 超容抛 ChromeAssetError。
"""
import json
import os
import struct

# 与 first/layout.h 保持一致
LBA_CHROME_MANIFEST = 30000
LBA_CHROME_BLOB_BASE = 30200
CHROME_ENTRY_BYTES = 272
CHROME_MANIFEST_MAX = 256
CHROME_NAME_BYTES = 256
SECTOR_BYTES = 512


class ChromeAssetError(Exception):
    """Chrome 资产清单解析/注入失败 (缺失、超容等)。"""


def load_manifest(manifest_path):
    """读取 manifest.json; 文件不存在返回 None (调用方按缺失处理)。"""
    if not os.path.isfile(manifest_path):
        return None
    with open(manifest_path, encoding="utf-8") as f:
        return json.load(f)


def validate(manifest, assets_dir):
    """检查清单可用性。

    返回 (usable, missing):
      - usable=False 表示本体缺失, 运行时须降级到原生浏览器;
      - missing 为缺失文件的逻辑路径列表 (size<=0 或磁盘文件不存在)。
    """
    if not manifest:
        return False, []
    files = manifest.get("files") or []
    if not files:
        return False, []
    missing = []
    for entry in files:
        p = entry.get("path", "")
        rel = p.lstrip("/")
        fp = os.path.join(assets_dir, rel) if rel else ""
        size = entry.get("size", 0)
        if size <= 0 or not fp or not os.path.isfile(fp):
            missing.append(p)
    usable = len(missing) == 0
    return usable, missing


def _check_sum(data):
    """简化校验和 (累加), 供 linux_blob 清单项 check 字段使用。"""
    return sum(data) & 0xFFFFFFFF


def inject(image_path, manifest, assets_dir, disk_sectors):
    """把清单中可用的文件注入镜像 FSCH 区。

    返回 (injected_count, skipped_count)。超容抛 ChromeAssetError。
    """
    files = manifest.get("files") or []
    entries = []
    cursor_lba = LBA_CHROME_BLOB_BASE
    disk_bytes = int(disk_sectors) * SECTOR_BYTES
    for entry in files:
        p = entry.get("path", "")
        rel = p.lstrip("/")
        fp = os.path.join(assets_dir, rel) if rel else ""
        size = entry.get("size", 0)
        if size <= 0 or not fp or not os.path.isfile(fp):
            continue  # size=0 视为未提供, 只告警
        with open(fp, "rb") as f:
            data = f.read()
        nsecs = (len(data) + SECTOR_BYTES - 1) // SECTOR_BYTES
        if (cursor_lba + nsecs) * SECTOR_BYTES > disk_bytes:
            raise ChromeAssetError(
                "chrome_assets_overflow: %s (lba=%d, secs=%d)" % (p, cursor_lba, nsecs))
        entries.append({
            "path": p, "data": data,
            "lba": cursor_lba, "size": len(data), "check": _check_sum(data),
        })
        cursor_lba += nsecs

    if not entries:
        return 0, len(files)
    if len(entries) > CHROME_MANIFEST_MAX:
        raise ChromeAssetError("chrome_assets_too_many: %d > %d"
                               % (len(entries), CHROME_MANIFEST_MAX))

    with open(image_path, "r+b") as f:
        hdr = struct.pack("<4sI", b"FSCH", len(entries))
        f.seek(LBA_CHROME_MANIFEST * SECTOR_BYTES)
        f.write(hdr.ljust(SECTOR_BYTES, b"\0"))
        for i, e in enumerate(entries):
            buf = bytearray(CHROME_ENTRY_BYTES)
            nb = e["path"].encode("utf-8")[:CHROME_NAME_BYTES - 1]
            buf[:len(nb)] = nb
            struct.pack_into("<QII", buf, CHROME_NAME_BYTES,
                             e["size"], e["lba"], e["check"])
            byte_off = i * CHROME_ENTRY_BYTES
            sec = LBA_CHROME_MANIFEST + 1 + byte_off // SECTOR_BYTES
            in_sec = byte_off % SECTOR_BYTES
            f.seek(sec * SECTOR_BYTES + in_sec)
            f.write(bytes(buf))
        for e in entries:
            padded = e["data"].ljust(
                (len(e["data"]) + SECTOR_BYTES - 1) // SECTOR_BYTES * SECTOR_BYTES, b"\0")
            f.seek(e["lba"] * SECTOR_BYTES)
            f.write(padded)
    return len(entries), len(files) - len(entries)
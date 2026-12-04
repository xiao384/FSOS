#!/usr/bin/env python3
# make_uefi_disk.py - 构造 FSOS 的 UEFI 可启动磁盘镜像
#
# 布局 (必须与 first/boot/uefi/main.c 的常量一致):
#   LBA 0           保护型 MBR (PMBR)
#   LBA 1           GPT 主头
#   LBA 2..33       GPT 分区表 (主)
#   LBA 34..ES      ESP 分区 (FAT32): \EFI\BOOT\BOOTX64.EFI 和 KERNEL.BIN
#   layout.h LBA_BIGBIN_HDR / LBA_BIGBIN: FSBI / BusyBox 原始区 (在 ESP 内保留坏簇)
#   LBA ~DISK-33..             GPT 备份分区表 / 备份头
#
# 说明:
#   * 固定磁盘的 ESP 必须是 FAT32 (UEFI 规范要求; FAT12/16 仅允许可移动介质)。
#     故 ESP 取约 33MB, 1 扇区/簇 => 超过 65525 数据簇, 确为 FAT32。
#   * 目录项首簇: 低 16 位在偏移 26-27, 高 16 位在偏移 20-21。早期版本错把首簇
#     写进高 16 位、低 16 位留 0, 导致真实固件读到 first<<16 而找不到文件 -> "No Media"。
#     此处已修正。
#   * 内核 KERNEL.BIN 现在作为【文件】放在 ESP 根目录, 由 UEFI 加载器按文件名读取,
#     不再是焊死在固定 LBA 的裸扇区 —— 这是"OS 装在硬盘上"而非 Live/PE 镜像的关键。
#   * 内核数据区 (layout.h LBA_USER_SB..FS 数据区末尾 = PERSIST_LBA_START..END) 落在
#     ESP 声明范围内, 但内核用自身 ATA PIO 按绝对 LBA 访问, 与文件系统无关。为防 FAT
#     把这些簇分配给 KERNEL.BIN 造成冲突, 构造时把对应簇标为坏簇保留 (簇号由 BPB
#     几何动态算出, 见 reserve_persistence_clusters), 分配器跳过它们。
import sys, struct, argparse, os, types, warnings, subprocess, tempfile
from layout_parse import load_layout

_LAYOUT = load_layout()

# pyfatfs 在 flush_fat 时会就 "多份 FAT 表不一致" 打印无害 UserWarning (本镜像
# FAT 镜像由库内部处理, 实际只读首份), 但该警告走 stderr, 在调用方
# $ErrorActionPreference='Stop' 下会被 PowerShell 当成 NativeCommandError 中断构建。
# 这里直接抑制, 避免误判。
warnings.filterwarnings("ignore")

# pyfatfs 依赖 fs 包, 而 fs 需要 pkg_resources (本机 setuptools 已不附带)。
# 提供一个最小 shim 即可让 pyfatfs 正常导入。
if 'pkg_resources' not in sys.modules:
    _pr = types.ModuleType('pkg_resources')
    _pr.declare_namespace = lambda name: None
    sys.modules['pkg_resources'] = _pr

SECTOR = 512
ESP_START = 34
ESP_SECTORS = 67500           # ~33 MB: 1 扇区/簇 -> 66412 数据簇 (>=65525 => 确为 FAT32)
FAT_RESERVED = 32
FAT_NUM = 2
FAT_SECTORS = 1024           # 每 FAT 占用扇区 (容纳 ~13 万簇 * 4 字节)
ROOT_CLUSTER = 2             # FAT32 根目录首簇

ESP_TYPE_GUID = (0xC12A7328, 0xF81F, 0x11D2, bytes([0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B]))

# M0-T3: GPT 项数组容量与安装分区模板。
# 模板只描述"角色 -> 类型/GUID/大小策略"，不写死系统/数据/恢复分区的绝对 LBA；
# 实际偏移由安装事务在目标盘上按角色分配。
GPT_ENTRY_CAPACITY = 128
PARTITION_TEMPLATE = [
    {"role": "esp", "type": 0xEF00,
     "guid": "C12A7328-F81F-11D2-BA4B-00A0C93EC93B",
     "size_policy": "esp_sectors"},
    {"role": "system", "type": 0x8300,
     "guid": "4F534653-0000-4000-8000-000000000001",
     "size_policy": "install_txn"},
    {"role": "data", "type": 0x8301,
     "guid": "4F534653-0000-4000-8000-000000000002",
     "size_policy": "install_txn"},
    {"role": "recovery", "type": 0x8302,
     "guid": "4F534653-0000-4000-8000-000000000003",
     "size_policy": "install_txn"},
]


def partition_template():
    """返回 GPT 角色模板副本（不含绝对 LBA）。"""
    return [dict(item) for item in PARTITION_TEMPLATE]

# ---------- 解释器模块 (C/C++ 25 / Java 26 SE) ----------
# 模块 blob 放在 ESP 之后的"未分区空间", 内核运行时用自身 ATA PIO 按 LBA 读取
# (按需载入, 空闲不驻留内存)。以下常量必须与 first/user/module.h / first/layout.h 完全一致。
# 每模块窗口 1GB (2097152 扇区); 两模块共 2GB, 位于 4GB 磁盘高位, 远离 UEFI ESP
# (LBA 34..34+ESP_SECTORS-1)。
MOD_SECTORS  = _LAYOUT.MOD_REGION_SECTORS
MOD_CINT_LBA = _LAYOUT.LBA_MOD_CINT
MOD_JVM_LBA  = _LAYOUT.LBA_MOD_JVM

# ---------- CRC32 (IEEE 802.3) ----------
def crc32(data):
    crc = 0xFFFFFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xEDB88320
            else:
                crc >>= 1
    return crc ^ 0xFFFFFFFF

def guid_bytes(d1, d2, d3, d4):
    return struct.pack('<IHH', d1, d2, d3) + d4

# ---------- FAT32 构造 ----------
# 内核 ATA 持久化区 (layout.h LBA_USER_SB..FS 数据区末尾) 按绝对 LBA 由内核直接访问。
# 该区恰好落在 ESP 数据区内 (具体簇号随 pyfatfs 几何变化, 需动态计算),
# 若不保留, KERNEL.BIN (3.6MB) 的文件链必然覆盖这些簇 -> 内核写持久化会
# 破坏磁盘上的 KERNEL.BIN, 下次按文件名引导读到损坏内核。故必须在写文件前
# 把这些簇标为坏簇, 让 pyfatfs 分配器跳过 (PyFat.allocate_bytes 会跳过
# BAD_CLUSTER)。
PERSIST_LBA_START = _LAYOUT.LBA_USER_SB
PERSIST_LBA_END   = _LAYOUT.LBA_FS_DATA + 2048 - 1  # FS_DATA_SECS


def busybox_regions(data, layout=None):
    """Validate the same FSBI payload bounds used by linux_blob_open_busybox."""
    layout = layout or _LAYOUT
    size = len(data)
    hdr = layout.LBA_BIGBIN_HDR
    start = layout.LBA_BIGBIN
    sectors = (size + SECTOR - 1) // SECTOR
    end = start + sectors - 1
    if size < 64 or size > 0xffffffff:
        raise ValueError("BusyBox size must fit the FSBI u32 field and an ELF64 header")
    if not (ESP_START <= hdr < start and end < ESP_START + ESP_SECTORS):
        raise ValueError("BusyBox header/payload overlap or lie outside the ESP")
    if end >= layout.DISK_SECTORS - 33:
        raise ValueError("BusyBox payload overlaps the backup GPT or exceeds disk bounds")
    if end >= layout.LBA_CHROME_MANIFEST:
        raise ValueError("BusyBox payload overlaps the Chrome region")
    regions = [("BusyBox header", hdr, hdr), ("BusyBox payload", start, end)]
    persist_start = layout.LBA_USER_SB
    persist_end = layout.LBA_FS_DATA + 2048 - 1
    for name, first, last in regions:
        if first <= persist_end and last >= persist_start:
            raise ValueError("%s overlaps the persistence region" % name)
    if (data[:7] != b"\x7fELF\x02\x01\x01" or
            struct.unpack_from("<HHI", data, 16) not in ((2, 62, 1), (3, 62, 1)) or
            struct.unpack_from("<H", data, 52)[0] != 64):
        raise ValueError("BusyBox must be a little-endian x86-64 ELF executable")
    return regions


def load_busybox(path=None):
    """Use the BIOS build's vendored resource; an explicit missing path is an error."""
    explicit = path is not None
    if path is None:
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                            "vendor", "busybox.x86_64")
    if not os.path.isfile(path) and not explicit:
        print("  busybox.x86_64 not vendored (skip; run tools/fetch_busybox.py); "
              "Linux shell unavailable in this image")
        return None
    with open(path, "rb") as stream:
        data = stream.read()
    busybox_regions(data)
    return data

def reserve_persistence_clusters(tmp_img, layout=None):
    """把全局磁盘 LBA PERSIST_LBA_START..END 对应的 ESP 数据簇在 FAT 表 (两副本) 中
    直接标为坏簇 (0x0FFFFFF7)。

    必须在 pf.mkfs() + flush_fat() 之后、PyFatFS 打开写文件之前调用: PyFatFS
    打开时从磁盘重新解析 FAT, 读到坏簇后分配器 (allocate_bytes) 会跳过它们,
    KERNEL.BIN 等文件链因而不会占用内核持久化区。

    不依赖 pyfatfs 的内存 fat 视图 (mkfs 后其内部 fat list 是占位态), 直接对
    文件字节打补丁最可靠。
    """
    layout = layout or _LAYOUT
    return reserve_raw_clusters(tmp_img, [("persistence", layout.LBA_USER_SB,
                                          layout.LBA_FS_DATA + 2048 - 1)])


def reserve_raw_clusters(tmp_img, regions):
    """Reserve complete FAT clusters before allocating files; reject metadata/used clusters."""
    with open(tmp_img, "rb") as f:
        vol0 = f.read(SECTOR)
    def u16(b,o): return int.from_bytes(b[o:o+2],'little')
    def u32(b,o): return int.from_bytes(b[o:o+4],'little')
    rsvd = u16(vol0, 14)
    numfats = vol0[16]
    fatsz = u32(vol0, 36)          # FATSz32
    spc = vol0[13]
    first_data = rsvd + numfats * fatsz          # 卷内首个数据扇区 (簇2)
    total = u32(vol0, 32)
    if (u16(vol0, 11) != SECTOR or not spc or spc & (spc - 1) or
            not rsvd or not numfats or not fatsz or total <= first_data or
            total * SECTOR > os.path.getsize(tmp_img)):
        raise ValueError("Invalid FAT32 geometry for raw-region reservation")
    clusters = (total - first_data) // spc
    patch = set()
    for name, first, last in regions:
        if (first > last or first < ESP_START + first_data or
                last >= ESP_START + first_data + clusters * spc):
            raise ValueError("%s overlaps FAT metadata or lies outside FAT data clusters" % name)
        first_cl = 2 + (first - ESP_START - first_data) // spc
        last_cl = 2 + (last - ESP_START - first_data) // spc
        if last_cl * 4 + 4 > fatsz * SECTOR:
            raise ValueError("%s exceeds the FAT entry table" % name)
        patch.update(range(first_cl, last_cl + 1))
    if not patch:
        return 0

    with open(tmp_img, "r+b") as f:
        # Validate every copy before modifying any entry, including the root directory.
        for i in range(numfats):
            fat_base = (rsvd + i * fatsz) * SECTOR
            for cl in patch:
                f.seek(fat_base + cl * 4)
                value = struct.unpack("<I", f.read(4))[0] & 0x0fffffff
                if value not in (0, 0x0ffffff7):
                    raise ValueError("Raw region overlaps allocated FAT cluster %d" % cl)
        # 对每个 FAT 副本: 起始卷内字节 = (rsvd + i*fatsz) * SECTOR
        for i in range(numfats):
            fat_base = (rsvd + i * fatsz) * SECTOR
            for cl in patch:
                f.seek(fat_base + cl * 4)
                f.write(struct.pack('<I', 0x0FFFFFF7))
    return len(patch)

def build_fat32(efi_data, kernel_data, busybox_data=None, layout=None):
    """用真实 FAT 实现 (pyfatfs) 构造合规的 FAT32 ESP, 让 VMware 的 EDK2
    FAT 驱动能够可靠挂载。早期手搓 FAT32 存在若干 EDK2 不接受的边界问题
    (如根目录簇在 FAT 表中未置 EOC), 故改用标准库生成。

    说明:
      * 固定磁盘 ESP 必须是 FAT32 (UEFI 规范; FAT12/16 仅允许可移动介质)。
      * 文件布局: EFI/BOOT/BOOTX64.EFI (UEFI 应用) 与 KERNEL.BIN (内核,
        由 UEFI 加载器按文件名读取) —— OS-on-disk 形态的关键。
      * 内核 ATA 持久化区 (layout.h LBA_USER_SB..FS 数据区末尾) 落在 ESP 声明范围内,
        但内核用自身 ATA PIO 按绝对 LBA 访问。为防止 FAT 把持久化簇分配给
        KERNEL.BIN 造成冲突 (内核写持久化 = 破坏磁盘上的内核文件), 构造时
        把对应簇标为坏簇, 分配器跳过它们 (reserve_persistence_clusters)。
    """
    from pyfatfs.PyFat import PyFat
    from pyfatfs.PyFatFS import PyFatFS
    layout = layout or _LAYOUT
    regions = busybox_regions(busybox_data, layout) if busybox_data is not None else []
    esp_size = ESP_SECTORS * SECTOR
    with tempfile.TemporaryDirectory(prefix="fsos-esp-") as directory:
        tmp = os.path.join(directory, "esp.img")
        with open(tmp, "wb") as f:
            f.truncate(esp_size)

        pf = PyFat()
        try:
            pf.mkfs(tmp, fat_type=PyFat.FAT_TYPE_FAT32, size=esp_size,
                    sector_size=SECTOR, number_of_fats=2, label="FSOS UEFI")
            # Flush the root cluster, then close before patching disk FAT copies.
            pf.flush_fat()
        finally:
            if pf.initialized:
                pf.close()
        nres = reserve_persistence_clusters(tmp, layout)
        print('  persistence LBA %d..%d -> reserved %d clusters as bad (safe for kernel ATA)'
              % (layout.LBA_USER_SB, layout.LBA_FS_DATA + 2048 - 1, nres))
        if regions:
            nres = reserve_raw_clusters(tmp, regions)
            print('  BusyBox raw regions -> reserved %d FAT clusters as bad' % nres)

        with PyFatFS(tmp, read_only=False, utc=True) as fs:
            fs.makedir("EFI")
            fs.makedir("EFI/BOOT")
            with fs.openbin("EFI/BOOT/BOOTX64.EFI", "wb") as f:
                f.write(bytes(efi_data))
            with fs.openbin("KERNEL.BIN", "wb") as f:
                f.write(bytes(kernel_data))

        if busybox_data is not None:
            with open(tmp, "r+b") as f:
                f.seek((layout.LBA_BIGBIN_HDR - ESP_START) * SECTOR)
                f.write(struct.pack("<4sI", b"FSBI", len(busybox_data)).ljust(SECTOR, b"\0"))
                f.seek((layout.LBA_BIGBIN - ESP_START) * SECTOR)
                f.write(busybox_data)
                f.write(b"\0" * (-len(busybox_data) % SECTOR))
            print('  LBA %d: busybox.x86_64 (%d bytes, FSBI header at LBA %d)'
                  % (layout.LBA_BIGBIN, len(busybox_data), layout.LBA_BIGBIN_HDR))
        with open(tmp, "rb") as f:
            return f.read()

# ---------- GPT 构造 ----------
def build_gpt(disk_sectors, esp_img, fout):
    # 以稀疏文件流式写入, 避免 4GB bytearray 占用内存 (OOM)。
    # PMBR (保护型 MBR): 分区表项位于偏移 446, 必须含一个 0xEE 类型分区覆盖全盘,
    # 否则 UEFI 固件不识别 GPT -> 报 "No Media" 找不到可启动设备。
    pmbr = bytearray(SECTOR)
    p = 446
    pmbr[p+0] = 0x00                       # 非可启动
    pmbr[p+1:p+4] = bytes([0x00, 0x00, 0x02])  # CHS 起始 (占位)
    pmbr[p+4] = 0xEE                       # 分区类型: 保护型 GPT (关键!)
    pmbr[p+5:p+8] = bytes([0xFE, 0xFF, 0xFF])  # CHS 结束
    struct.pack_into('<I', pmbr, p+8, 1)          # LBA 起始 = 1
    struct.pack_into('<I', pmbr, p+12, disk_sectors - 1)  # LBA 数量 = 全盘
    pmbr[510] = 0x55; pmbr[511] = 0xAA
    fout.seek(0); fout.write(pmbr)

    disk_guid = guid_bytes(0x12345678, 0x9ABC, 0xDEF0, bytes([0x01,0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF]))
    part_guid = guid_bytes(0x11223344, 0x5566, 0x7788, bytes([0x88,0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF]))

    entries = bytearray(128 * 128)
    if len(entries) // 128 < GPT_ENTRY_CAPACITY:
        raise RuntimeError("GPT entries capacity %d < %d"
                           % (len(entries) // 128, GPT_ENTRY_CAPACITY))
    e = bytearray(128)
    e[0:16] = guid_bytes(*ESP_TYPE_GUID)
    e[16:32] = part_guid
    struct.pack_into('<Q', e, 32, ESP_START)
    struct.pack_into('<Q', e, 40, ESP_START + ESP_SECTORS - 1)
    struct.pack_into('<Q', e, 48, 0)
    name = 'ESP'.encode('utf-16-le')
    e[56:56 + len(name)] = name
    entries[0:128] = e
    entries_crc = crc32(entries)

    def make_header(current, backup, entries_lba):
        h = bytearray(92)
        h[0:8] = b'EFI PART'
        struct.pack_into('<I', h, 8, 0x00000100)
        struct.pack_into('<I', h, 12, 92)
        struct.pack_into('<I', h, 16, 0)
        struct.pack_into('<I', h, 20, 0)
        struct.pack_into('<Q', h, 24, current)
        struct.pack_into('<Q', h, 32, backup)
        struct.pack_into('<Q', h, 40, 34)                # first usable
        struct.pack_into('<Q', h, 48, disk_sectors - 34)  # last usable
        h[56:72] = disk_guid
        struct.pack_into('<Q', h, 72, entries_lba)
        struct.pack_into('<I', h, 80, 128)
        struct.pack_into('<I', h, 84, 128)
        struct.pack_into('<I', h, 88, entries_crc)
        crc = crc32(h)
        struct.pack_into('<I', h, 16, crc)
        return h

    primary_hdr = make_header(1, disk_sectors - 1, 2)
    backup_hdr = make_header(disk_sectors - 1, 1, disk_sectors - 33)

    fout.seek(1 * SECTOR); fout.write(primary_hdr)
    fout.seek(2 * SECTOR); fout.write(entries)
    fout.seek((disk_sectors - 33) * SECTOR); fout.write(entries)
    # 注意: 按备份头实际长度切片写入 (不可整体切片赋值, 此处为文件对象写)
    bh_off = (disk_sectors - 1) * SECTOR
    fout.seek(bh_off); fout.write(backup_hdr)

    esp_off = ESP_START * SECTOR
    fout.seek(esp_off); fout.write(esp_img)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kernel', required=True, help='kernel_clean.bin')
    ap.add_argument('--efi', required=True, help='BOOTX64.EFI')
    ap.add_argument('--out', required=True, help='output raw disk image')
    ap.add_argument('--busybox', help='BusyBox ELF override (default: tools/vendor/busybox.x86_64)')
    ap.add_argument('--cint', default=None, help='removed: embedded interpreter modules are not supported')
    ap.add_argument('--jvm', default=None, help='removed: embedded interpreter modules are not supported')
    args = ap.parse_args()
    if args.cint or args.jvm:
        ap.error("Embedded interpreter modules have been removed from FSOS delivery images")

    with open(args.efi, 'rb') as f:
        efi_data = f.read()
    with open(args.kernel, 'rb') as f:
        kernel = f.read()

    ksectors = (len(kernel) + SECTOR - 1) // SECTOR
    # 4GB 磁盘: 取 8388608 扇区, 并容纳 PMBR/GPT + ESP + 模块区 (6097152+2097152)
    DISK_SECTORS = max(ESP_START + ESP_SECTORS + 34, MOD_JVM_LBA + MOD_SECTORS + 34,
                       _LAYOUT.DISK_SECTORS)
    assert ksectors * SECTOR <= ESP_SECTORS * SECTOR - 4096*1024, 'kernel too big for ESP'

    try:
        busybox_data = load_busybox(args.busybox)
        esp = build_fat32(efi_data, kernel, busybox_data)
    except (OSError, ValueError) as exc:
        ap.error(str(exc))
    disk_size = DISK_SECTORS * SECTOR
    # 以稀疏文件创建 4GB 磁盘 (截断即分配元数据, 内容按需写入)
    with open(args.out, 'wb') as f:
        f.truncate(disk_size)
    with open(args.out, 'r+b') as f:
        build_gpt(DISK_SECTORS, esp, f)

    print('UEFI disk image: %s' % args.out)
    print('  size = %d bytes (%d GB)' % (disk_size, disk_size // (1024*1024*1024)))
    print('  ESP  LBA %d..%d (FAT32, %d sectors)' % (ESP_START, ESP_START+ESP_SECTORS-1, ESP_SECTORS))
    print('  Embedded interpreter modules: excluded')
    print('  KERNEL.BIN = %d bytes (file in ESP root, loaded by filename)' % len(kernel))

if __name__ == '__main__':
    main()

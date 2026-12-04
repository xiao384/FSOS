// layout.h - 磁盘布局唯一权威定义
//
// 重要: 所有持久化区域必须集中在此定义, 禁止在各模块内硬编码 LBA。
//
// 历史教训: 用户库曾硬编码在 LBA 64/65、Python 文件系统在 LBA 300/320,
// 二者都落在内核镜像内部 (内核自 LBA 9 起), 于是"保存数据"就等于"覆盖内核代码":
//   首次启动 -> user_init()/write_file() 写盘 -> 内核代码被覆盖
//           -> 之后每次启动都读到坏内核 -> 随机 #UD/#PF/双故障
// 该故障极难定位 (表现为"偶发启动失败")。因此所有区域必须:
//   1) 位于内核之后 (LBA_KERNEL_END_MAX 之后)
//   2) 彼此不重叠
//   3) 由 build-mingw.ps1 在构建时校验
//
// 镜像容量 8388608 扇区 = 4GB (GB 级重布局: 内核/堆/模块窗口/数据统一映射于 0..4GB 恒等地址空间, VM 内存 4096MB 覆盖模块窗口), 布局如下:
//
//   LBA 0           引导扇区
//   LBA 1..8        二级引导 loader
//   LBA 9 ..       内核镜像 (最多 KERNEL_MAX_SECTORS 个扇区)
//   LBA 7000       用户库超级块
//   LBA 7001       用户库记录
//   LBA 7040       Python krn 文件系统目录
//   LBA 7060       krn 文件系统数据 (FS_DATA_SECS=2048 扇区 = 64 文件 x 32 扇区)
//   LBA 7020       系统配置区 (root 可修改: 主题/配色/启动项等)
//
#ifndef LAYOUT_H
#define LAYOUT_H

// ---- 镜像容量 ----
#define DISK_SECTORS        8388608     // 4GB (512B/扇区; LBA28 上限 2^28≈137GB 足够)

// ---- 引导 ----
#define LBA_BOOT            0
#define LBA_LOADER          1
#define LBA_KERNEL          9

// ---- 内核之后的数据区 ----
// 2026-10: 内核镜像 (含 MicroPython + VFS + Linux 兼容 shell) 体积增大,
// 数据区起点从 6000 迁移到 7000, 给内核留出约 7000-9=6991 扇区 (≈3.5MB) 空间。
#define LBA_USER_SB         7000        // 用户库超级块
#define LBA_USER_REC        7001        // 用户库记录 (UserRec[16])
#define LBA_FS_DIR          7040        // krn 文件系统目录 (FS_DIR_SECS 扇区, 见 filesys.h)
#define LBA_SYSCONF         7020        // 系统配置区 (4 扇区)
#define LBA_FS_DATA         7060        // krn 文件系统数据 (FS_DATA_SECS 扇区, 位于 SYSCONF 与模块间空闲区)

// ---- 大二进制原始区 (阶段6: 静态 busybox 等, 超过 FS 单文件上限) ----
#define LBA_BIGBIN_HDR      9300        // 元数据: "FSBI" + u32 大小
#define LBA_BIGBIN          9312        // 原始 ELF 内容 (按扇区流式读取)

// ---- Chrome 资产区 (chrome_browser_complete: 多 blob 清单 + LBA 直读流式装载) ----
// 注意: 必须避开 LBA_BIGBIN(9312) 起的 busybox 内容区 (实测约占 9312~11341 扇区),
//       且位于 LBA_MOD_CINT(4000000) 之前。构建期由 kernel_build.py 校验不重叠。
#define LBA_CHROME_MANIFEST  30000      // 清单头 (1 扇区): "FSCH" + u32 count
#define LBA_CHROME_BLOB_BASE 30200      // 清单项区 (MANIFEST+1 起) 与 blob 内容起点

// ---- 解释器模块 (按需从磁盘读入预留高地址窗口, 运行完即释放) ----
// 必须与 first/user/module.h 的 MOD_*_VA/MOD_SECTORS 及 first/tools/make_uefi_disk.py
// 的 MOD_*_LBA 完全一致。每模块窗口 1GB, 两模块共 2GB, 位于 4GB 磁盘高位避开 UEFI ESP(≤131105)。
#define LBA_MOD_CINT        4000000     // CINT.MOD
#define LBA_MOD_JVM         6097152     // JVM.MOD (= CINT + 2097152)
#define MOD_REGION_SECTORS  2097152     // 每模块保留扇区 (1GB)

// 内核可用扇区数上限 (构建脚本据此校验内核是否越界)
// 注意: 该值为算式结果 7000 - 9 = 6991, 与 tools/build_config.py 的 KERNEL_MAX_WARN 一致。
// (历史注释曾写 3791 —— 那是数据区起点还在 3800 时的旧值, 迁移到 7000 后未同步。)
#define KERNEL_MAX_SECTORS  (LBA_USER_SB - LBA_KERNEL)   // 6991

// ---- 分区角色 (M0-T3) ----
// 注意: 分区由安装事务在目标盘上分配; 镜像内不预留绝对 LBA。
typedef enum {
    PART_ROLE_ESP = 0,
    PART_ROLE_SYSTEM,
    PART_ROLE_DATA,
    PART_ROLE_RECOVERY
} part_role_t;

// GPT 类型码 (仅用于安装模板/分区视图, 不落绝对 LBA)
#define PART_TYPE_ESP       0xEF00
#define PART_TYPE_SYSTEM    0x8300
#define PART_TYPE_DATA      0x8301
#define PART_TYPE_RECOVERY  0x8302

// 角色 GUID 字符串 (与 make_uefi_disk.py 的模板一致)
#define PART_GUID_ESP       "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
#define PART_GUID_SYSTEM    "4F534653-0000-4000-8000-000000000001"
#define PART_GUID_DATA      "4F534653-0000-4000-8000-000000000002"
#define PART_GUID_RECOVERY  "4F534653-0000-4000-8000-000000000003"

#endif // LAYOUT_H

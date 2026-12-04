// linux_blob.h - ELF 来源抽象层 (chrome_browser_complete T1.1)
//
// 统一 VFS 小文件 (<= FS_MAX_SIZE=16KB) 与磁盘原始区大二进制 (LBA 直读, 无 16KB
// 限制) 的读取语义, 为 linux_elf_loader 提供 pread 风格接口。
//
// 来源优先级: 资产清单 → VFS → 明确安装的 BusyBox 命令路径。
#ifndef LINUX_BLOB_H
#define LINUX_BLOB_H

#include <stdint.h>
#include "vfs.h"     // VFS_PATH_MAX

// ELF 来源类型
typedef enum {
    LINUX_BLOB_NONE = 0,
    LINUX_BLOB_VFS,      // 走 vfs/filesys (单文件 <= FS_MAX_SIZE)
    LINUX_BLOB_DISK,     // 走磁盘原始区 blob (LBA 直读, 无 16KB 限制)
    LINUX_BLOB_MEM       // S1.7: 内存源 (测试/内嵌, 生产与测试同路径)
} linux_blob_kind_t;

#define LINUX_BLOB_MANIFEST_MAX   256                          // 清单项上限
#define LINUX_BLOB_MAX_SIZE       (2ULL * 1024 * 1024 * 1024)  // 单 blob 上限 2GB
#define LINUX_BLOB_ENTRY_BYTES    272                          // 清单项布局: name[256]+u64+u32+u32

typedef struct {
    linux_blob_kind_t kind;
    char     path[VFS_PATH_MAX];   // 逻辑路径 (清单键 / VFS 路径)
    uint64_t size;                 // 字节数
    uint32_t lba;                  // LINUX_BLOB_DISK: 起始 LBA; 否则 0
    uint32_t check;                // 清单校验和 (简化)
    int      ofd;                  // LINUX_BLOB_VFS: vfs 句柄; 否则 -1
    const uint8_t* mem;            // S1.7: LINUX_BLOB_MEM 的内存基址
} linux_blob_t;

typedef struct {
    char     name[VFS_PATH_MAX];   // 如 "/opt/chrome/chrome"
    uint64_t size;
    uint32_t lba;
    uint32_t check;
    int      in_use;
} linux_blob_manifest_entry_t;

typedef struct {
    int  count;
    int  loaded;                    // 清单是否已从磁盘加载
    linux_blob_manifest_entry_t entries[LINUX_BLOB_MANIFEST_MAX];
} linux_blob_manifest_t;

// 从磁盘加载清单 (成功 0; 清单缺失返回负码但不崩溃, 后续全部回退 VFS)
int  linux_blob_manifest_load(void);

// 只读访问当前清单 (未加载时返回零清单)
const linux_blob_manifest_t* linux_blob_manifest(void);

// 路径是否存在 (清单命中或 VFS 探测)
int  linux_blob_exists(const char* path);

// 打开来源 (成功 0 / -2(-ENOENT) / -22(-EINVAL))
int  linux_blob_open(const char* path, linux_blob_t* out);

// Open the bundled FSBI raw image after checking its bounds and ELF identity.
// Used by the initial shell launch and the installed /bin BusyBox aliases.
int  linux_blob_open_busybox(linux_blob_t* out);

// Metadata for executable blobs absent from VFS (e.g. ash PATH lookup).
// Pass an absolute normalized path. Existing VFS files keep their metadata.
int  linux_blob_stat(const char* path, vfs_stat_t* out);

// pread 语义读取 (越界返回 -22; 读盘失败返回 -5)
int  linux_blob_read(const linux_blob_t* b, uint64_t off, void* buf, int len);

uint64_t linux_blob_size(const linux_blob_t* b);
void linux_blob_close(linux_blob_t* b);
void linux_blob_reset(void);

#endif // LINUX_BLOB_H

// procfs.h - /proc 虚拟文件系统 (B3-T1)
//
// 按访问时动态生成 /proc 内容 (禁止静态预生成), 支持 /proc/self 解析为
// 当前进程自身。内容生成核心 procfs_generate 与 VFS 解耦, 便于单测。
#ifndef PROCFS_H
#define PROCFS_H

#include <stdint.h>

#define PROCFS_PATH_MAX     256
#define PROCFS_BUF_SIZE     4096
#define PROCFS_MAX_HANDLES  16
#define PROCFS_MAX_REGIONS  32

#define PROCFS_OSRELEASE    "0.2"
#define PROCFS_HOSTNAME     "fsos"
#define PROCFS_MAX_CPUS     16

typedef struct {
    int      in_use;
    uint64_t start;
    uint64_t end;
    uint64_t offset;
    char     perms[8];
    char     dev[8];
    int      inode;
    char     path[128];
} procfs_mem_region_t;

typedef struct {
    int  in_use;
    int  read_pos;
    int  content_len;
    char path[PROCFS_PATH_MAX];
    char content[PROCFS_BUF_SIZE];
} procfs_handle_t;

void procfs_init(void);

void procfs_set_self(int pid, int ppid, const char* exe, const char* cwd);
void procfs_set_cpu_count(int n);
void procfs_add_mem_region(uint64_t start, uint64_t end, const char* perms,
                           uint64_t offset, const char* dev, int inode,
                           const char* path);
void procfs_clear_mem_regions(void);

int  procfs_generate(const char* path, char* out, int cap);
int  procfs_open(const char* path);
int  procfs_read(int h, void* buf, int len);
int  procfs_close(int h);
int  procfs_getdents(int h, void* buf, int len);
int  procfs_is_proc_path(const char* path);
void procfs_reset(void);

procfs_handle_t* procfs_handle(int h);

#endif // PROCFS_H
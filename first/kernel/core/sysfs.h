// sysfs.h - /sys 虚拟文件系统 (B3-T2)
//
// 复用 procfs 的"open 动态生成 + 句柄读"机制, 提供 CPU 拓扑信息。
#ifndef SYSFS_H
#define SYSFS_H

#include <stdint.h>

#define SYSFS_PATH_MAX    256
#define SYSFS_BUF_SIZE    4096
#define SYSFS_MAX_HANDLES 8
#define SYSFS_MAX_CPUS    16

typedef struct {
    int  in_use;
    int  read_pos;
    int  content_len;
    char path[SYSFS_PATH_MAX];
    char content[SYSFS_BUF_SIZE];
} sysfs_handle_t;

void sysfs_init(void);
void sysfs_set_cpu_count(int n);
void sysfs_set_cpu_mhz(int mhz);

int  sysfs_generate(const char* path, char* out, int cap);
int  sysfs_open(const char* path);
int  sysfs_read(int h, void* buf, int len);
int  sysfs_close(int h);
int  sysfs_is_sys_path(const char* path);
void sysfs_reset(void);

sysfs_handle_t* sysfs_handle(int h);

#endif // SYSFS_H
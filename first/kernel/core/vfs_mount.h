// vfs_mount.h - K4-T4 全局挂载表（blkdev/fs2 未冻结时降级为阻塞）
#ifndef VFS_MOUNT_H
#define VFS_MOUNT_H

#include <stdint.h>

#define VFS_MOUNT_MAX 8

typedef struct {
    char     dev[16];
    char     target[64];
    uint32_t flags;
    int      state;
} mount_entry_t;

void vfs_mount_init(void);
int  vfs_mount(const char* dev, const char* target, uint32_t flags);
int  vfs_umount(const char* target);
int  vfs_mount_list(char* out, int cap);
int  vfs_mount_is_busy(const char* target);
int  vfs_mount_count(void);

#endif // VFS_MOUNT_H
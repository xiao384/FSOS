// vfs_quota.h - K4-T5 配额阈值骨架
#ifndef VFS_QUOTA_H
#define VFS_QUOTA_H

#include <stdint.h>

void vfs_quota_init(void);
int  vfs_quota_set(int soft_pct, int hard_pct);
int  vfs_quota_check(uint64_t used, uint64_t total);
int  vfs_quota_soft_pct(void);
int  vfs_quota_hard_pct(void);

#endif // VFS_QUOTA_H
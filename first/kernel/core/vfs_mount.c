// vfs_mount.c - K4-T4 全局挂载表骨架。
//
// 依赖 M0-T4 blkdev / M0-T6 FS2 尚未冻结（全仓无 blkdev_ops_t / part_probe /
// fs2_mount），按 tasks 口径返回 -EOPNOTSUPP + [degrade] feature=fsmount
// reason=blocked，禁止自造临时块设备结构。
#include "vfs_mount.h"
#include "serial.h"
#include <string.h>

static mount_entry_t g_mounts[VFS_MOUNT_MAX];
static int g_mount_count;
static int g_blocked_logged;

void vfs_mount_init(void) {
    g_mount_count = 0;
    g_blocked_logged = 0;
    memset(g_mounts, 0, sizeof g_mounts);
}

static void note_blocked(void) {
    if (g_blocked_logged) return;
    g_blocked_logged = 1;
    serial_debug_puts("[degrade] feature=fsmount reason=blocked\r\n");
}

int vfs_mount(const char* dev, const char* target, uint32_t flags) {
    if (!dev || !target) return -22;   /* -EINVAL */
    note_blocked();
    return -95;                        /* -EOPNOTSUPP: blkdev/fs2 未冻结 */
}

int vfs_umount(const char* target) {
    if (!target) return -22;
    for (int i = 0; i < g_mount_count; i++) {
        if (strcmp(g_mounts[i].target, target) == 0) {
            for (int k = i; k < g_mount_count - 1; k++) g_mounts[k] = g_mounts[k + 1];
            g_mount_count--;
            return 0;
        }
    }
    return -2;                         /* -ENOENT */
}

int vfs_mount_is_busy(const char* target) {
    (void)target;
    return 0;                          /* VFS 句柄表未公开: 保守返回不忙 */
}

int vfs_mount_count(void) { return g_mount_count; }

static int put_s(char* out, int cap, int pos, const char* s) {
    while (s && *s && pos < cap - 1) out[pos++] = *s++;
    if (cap > 0) out[pos] = 0;
    return pos;
}

int vfs_mount_list(char* out, int cap) {
    if (!out || cap <= 0) return -22;
    int pos = 0;
    if (g_mount_count == 0) {
        pos = put_s(out, cap, pos, "# no mounts\n");
        return pos;
    }
    for (int i = 0; i < g_mount_count; i++) {
        pos = put_s(out, cap, pos, g_mounts[i].dev);
        pos = put_s(out, cap, pos, " ");
        pos = put_s(out, cap, pos, g_mounts[i].target);
        pos = put_s(out, cap, pos, " rw 0 0\n");
    }
    return pos;
}
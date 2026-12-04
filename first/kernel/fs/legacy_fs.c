// legacy_fs.c - M0-T8 旧扁平区只读适配。
//
// 复用 filesys.c 的 fs_*_in 只读语义（含 NUL 文件用 fs_read_bin_in 逐字节读）；
// 所有写操作返回 -EROFS(-30)，不修改 filesys.c 的写路径与常量。
#include "legacy_fs.h"
#include "filesys.h"
#include <string.h>

static uint32_t g_dir_lba;
static int g_mounted;
static int g_write_attempts;

int legacy_mount(uint64_t dir_lba) {
    g_dir_lba = (uint32_t)dir_lba;
    g_mounted = 1;
    return 0;
}

int legacy_unmount(void) {
    g_mounted = 0;
    return 0;
}

int legacy_mounted(void) { return g_mounted; }

int legacy_write_attempts(void) { return g_write_attempts; }

const char* legacy_mount_point(void) { return LEGACY_MOUNT_POINT; }

int legacy_read(const char* name, void* buf, int cap, int* out_len) {
    if (!g_mounted) return -19;
    if (!name || !buf || cap <= 0) return -22;
    int n = fs_read_bin_in(g_dir_lba, name, (char*)buf, cap);
    if (n < 0) return n == LEGACY_EUCLEAN ? LEGACY_EUCLEAN : -2;
    if (out_len) *out_len = n;
    return 0;
}

int legacy_list(char* out, int cap) {
    if (!g_mounted) return -19;
    if (!out || cap <= 0) return -22;
    char names[64][FS_NAME_SZ];
    uint8_t types[64];
    int n = fs_list_in(g_dir_lba, names, types, 64);
    if (n < 0) return LEGACY_EUCLEAN;
    int pos = 0;
    for (int i = 0; i < n && pos < cap - 1; i++) {
        for (int k = 0; names[i][k] && pos < cap - 1; k++) out[pos++] = names[i][k];
        if (pos < cap - 1) out[pos++] = '\n';
    }
    out[pos] = 0;
    return pos;
}

int legacy_write(const char* name, const void* data, int len) {
    (void)name; (void)data; (void)len;
    g_write_attempts++;
    return LEGACY_EROFS;
}

int legacy_create(const char* name) {
    (void)name;
    g_write_attempts++;
    return LEGACY_EROFS;
}

int legacy_unlink(const char* name) {
    (void)name;
    g_write_attempts++;
    return LEGACY_EROFS;
}

int legacy_rename(const char* old_name, const char* new_name) {
    (void)old_name; (void)new_name;
    g_write_attempts++;
    return LEGACY_EROFS;
}

int legacy_mkdir(const char* name) {
    (void)name;
    g_write_attempts++;
    return LEGACY_EROFS;
}
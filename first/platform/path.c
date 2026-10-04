// path.c - Path API 实现 (gui_full_upgrade Phase 15)
//
// 实现状态核对 (本次核实, 未改变任何行为):
//   * 全部是纯字符串辅助函数, 不触碰磁盘;
//   * path_get_home() = "/" 与 path_get_temp() = "/tmp" 是**约定字符串** (静态常量,
//     调用方不得释放/修改), 本文件不会创建目录;
//   * "/tmp" 确实可用: 内核 vfs_init() 会在磁盘上确保 bin/etc/home/tmp/var/usr/
//     proc/dev/sys 存在 (见 vfs.c), 因此沙盒以 /tmp 作为工作根是成立的;
//   * path_normalize() 只折叠重复的 '/', **不**消解 "." 与 ".." (见 path.h 说明)。
#include "path.h"
#include <string.h>

static char g_home[] = "/";
static char g_temp[] = "/tmp";

char path_get_separator(void) { return '/'; }

int path_join(char* dst, int dst_size, const char* a, const char* b) {
    if (!dst || dst_size <= 0 || !a) return 0;
    int len = 0;
    strncpy(dst, a, dst_size - 1);
    dst[dst_size - 1] = 0;
    len = strlen(dst);
    if (len > 0 && dst[len - 1] != '/' && b && b[0] != '/' && len < dst_size - 1) {
        dst[len++] = '/';
        dst[len] = 0;
    }
    if (b && len < dst_size - 1) {
        strncpy(dst + len, b, dst_size - len - 1);
        dst[dst_size - 1] = 0;
    }
    return 1;
}

// 规范化: 仅折叠连续 '/' ("//a" -> "/a")。
// 注意: 不处理 "." / ".." 分量; 需要真正的路径消解请用 vfs_abs_path()。
void path_normalize(char* path) {
    if (!path) return;
    // 简化: 移除连续 /
    char* dst = path;
    char* src = path;
    while (*src) {
        if (*src == '/' && src[1] == '/') { src++; continue; }
        *dst++ = *src++;
    }
    *dst = 0;
}

// home 目录约定值 "/" (VFS 根; 普通用户家目录树为 /home/root, 由 vfs_init 创建)
const char* path_get_home(void) { return g_home; }

// 临时目录约定值 "/tmp": 目录由内核 vfs_init() 创建, 可直接作为沙盒工作根使用
const char* path_get_temp(void) { return g_temp; }

int path_is_absolute(const char* path) {
    return path && path[0] == '/';
}

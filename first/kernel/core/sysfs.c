// sysfs.c - /sys 虚拟文件系统实现 (B3-T2)
//
// 按访问时动态生成 CPU 拓扑信息, 句柄机制与 procfs 一致。
#include "sysfs.h"
#include "syslog.h"
#include <stddef.h>
#include <string.h>

static sysfs_handle_t g_s_handles[SYSFS_MAX_HANDLES];
static int g_s_cpu_count = 1;
static int g_cpu_mhz   = 2000;

static int s_starts_f(const char* s, const char* p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

static int s_app_s(char* b, int cap, int pos, const char* s) {
    while (*s && pos < cap - 1) b[pos++] = *s++;
    b[pos] = 0;
    return pos;
}

static int s_app_u64(char* b, int cap, int pos, uint64_t v) {
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && pos < cap - 1) b[pos++] = t[--n];
    b[pos] = 0;
    return pos;
}

static int gen_online(char* out, int cap) {
    int cores = g_s_cpu_count > 0 ? g_s_cpu_count : 1;
    int pos = s_app_s(out, cap, 0, "0");
    if (cores > 1) { pos = s_app_s(out, cap, pos, "-"); pos = s_app_u64(out, cap, pos, (uint64_t)(cores - 1)); }
    pos = s_app_s(out, cap, pos, "\n");
    return pos;
}

static int gen_freq(char* out, int cap, int kind) {
    uint64_t khz = (uint64_t)g_cpu_mhz * 1000;
    if (kind == 2) khz = khz * 3 / 2;   // max_freq
    int pos = s_app_u64(out, cap, 0, khz);
    pos = s_app_s(out, cap, pos, "\n");
    return pos;
}

int sysfs_generate(const char* path, char* out, int cap) {
    if (!path || !out || cap <= 0) return -2;
    if (!s_starts_f(path, "/sys/devices/system/cpu/")) return -2;
    const char* p = path + 24;

    if (strcmp(p, "online") == 0 || strcmp(p, "present") == 0 || strcmp(p, "possible") == 0)
        return gen_online(out, cap);

    if (!s_starts_f(p, "cpu")) return -2;
    const char* q = p + 3;
    int num = 0, i = 0, has = 0;
    while (q[i] >= '0' && q[i] <= '9') { num = num * 10 + (q[i] - '0'); i++; has = 1; }
    if (!has || q[i] != '/') return -2;
    int cores = g_s_cpu_count > 0 ? g_s_cpu_count : 1;
    if (num >= cores) return -2;
    const char* sub = q + i + 1;

    if (strcmp(sub, "cpufreq/cpuinfo_cur_freq") == 0)  return gen_freq(out, cap, 1);
    if (strcmp(sub, "cpufreq/cpuinfo_max_freq") == 0)  return gen_freq(out, cap, 2);
    if (strcmp(sub, "cpufreq/scaling_cur_freq") == 0)  return gen_freq(out, cap, 1);
    if (strcmp(sub, "topology/core_id") == 0) {
        int pos = s_app_u64(out, cap, 0, (uint64_t)num); pos = s_app_s(out, cap, pos, "\n"); return pos;
    }
    if (strcmp(sub, "topology/physical_package_id") == 0)
        return s_app_s(out, cap, 0, "0\n");
    return -2;
}

void sysfs_init(void) { memset(g_s_handles, 0, sizeof(g_s_handles)); }

void sysfs_set_cpu_count(int n) {
    if (n < 1) n = 1;
    if (n > SYSFS_MAX_CPUS) n = SYSFS_MAX_CPUS;
    g_s_cpu_count = n;
}

void sysfs_set_cpu_mhz(int mhz) { if (mhz > 0) g_cpu_mhz = mhz; }

int sysfs_open(const char* path) {
    if (!path) return -1;
    char tmp[SYSFS_BUF_SIZE];
    int n = sysfs_generate(path, tmp, SYSFS_BUF_SIZE);
    if (n < 0) return -1;
    for (int i = 0; i < SYSFS_MAX_HANDLES; i++) {
        if (g_s_handles[i].in_use) continue;
        sysfs_handle_t* h = &g_s_handles[i];
        h->in_use = 1;
        h->read_pos = 0;
        h->content_len = n;
        int j = 0;
        for (; path[j] && j < SYSFS_PATH_MAX - 1; j++) h->path[j] = path[j];
        h->path[j] = 0;
        memcpy(h->content, tmp, (size_t)n);
        return i;
    }
    return -1;
}

int sysfs_read(int h, void* buf, int len) {
    if (h < 0 || h >= SYSFS_MAX_HANDLES || !g_s_handles[h].in_use) return -1;
    if (!buf || len <= 0) return -1;
    sysfs_handle_t* sh = &g_s_handles[h];
    int remain = sh->content_len - sh->read_pos;
    if (remain <= 0) return 0;
    int n = (len < remain) ? len : remain;
    memcpy(buf, sh->content + sh->read_pos, (size_t)n);
    sh->read_pos += n;
    return n;
}

int sysfs_close(int h) {
    if (h < 0 || h >= SYSFS_MAX_HANDLES || !g_s_handles[h].in_use) return -1;
    g_s_handles[h].in_use = 0;
    return 0;
}

int sysfs_is_sys_path(const char* path) {
    if (!path) return 0;
    return s_starts_f(path, "/sys/") || strcmp(path, "/sys") == 0;
}

void sysfs_reset(void) {
    memset(g_s_handles, 0, sizeof(g_s_handles));
    g_s_cpu_count = 1;
    g_cpu_mhz = 2000;
}

sysfs_handle_t* sysfs_handle(int h) {
    if (h < 0 || h >= SYSFS_MAX_HANDLES || !g_s_handles[h].in_use) return 0;
    return &g_s_handles[h];
}
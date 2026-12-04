// procfs.c - /proc 虚拟文件系统实现 (B3-T1)
//
// 维护 procfs 句柄表 g_p_handles[], open 时按当前进程动态生成内容,
// read 从 content 按 read_pos 顺序拷贝, close 释放。
// /proc/self 解析为当前进程自身 (信息隔离)。
#include "procfs.h"
#include "port.h"      /* P0.7: /proc/ports */
#include "syslog.h"
#include "diag_perf.h"
#include "diag_syscall_stat.h"
#include "driver.h"
#include "diag_selftest.h"
#include "kheap.h"
#include "paging.h"
#include "pmm.h"
#include "mm_watermark.h"
#include "sched.h"
#include "diag_trace.h"
#include "sec_kptr.h"
#include "vfs_mount.h"
#include <stddef.h>
#include <string.h>

/* P0.7: 宿主测试未链接 port.c 时的弱回退（生产由 port.c 强符号覆盖） */
#if defined(__GNUC__)
__attribute__((weak))
#endif
int port_diag_generate(char* out, int cap) {
    if (!out || cap <= 0) return PORT_EINVAL;
    out[0] = 0;
    return 0;
}

// 解耦依赖 (避免 include vfs.h/linux.h 的 off_t 冲突)
int      sched_current_pid(void);
uint64_t phys_mem_total_bytes(void);
uint64_t phys_mem_used_bytes(void);

static procfs_handle_t     g_p_handles[PROCFS_MAX_HANDLES];
static procfs_mem_region_t g_regions[PROCFS_MAX_REGIONS];
static int                 g_region_count = 0;

static int  g_self_pid  = 0;
static int  g_self_ppid = 0;
static char g_self_exe[128] = "/opt/chrome/chrome";
static char g_self_cwd[PROCFS_PATH_MAX] = "/";
static int  g_p_cpu_count = 1;
static uint32_t g_uuid_seq = 0x12345678u;

// ---- 小工具 ----

static int p_starts(const char* s, const char* p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

static int p_app_s(char* b, int cap, int pos, const char* s) {
    while (*s && pos < cap - 1) b[pos++] = *s++;
    b[pos] = 0;
    return pos;
}

static int p_app_u64(char* b, int cap, int pos, uint64_t v) {
    char t[24]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && pos < cap - 1) b[pos++] = t[--n];
    b[pos] = 0;
    return pos;
}

static int app_hex(char* b, int cap, int pos, uint64_t v, int width) {
    char t[18]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0) { int d = (int)(v & 0xF); t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    while (n < width) t[n++] = '0';
    while (n > 0 && pos < cap - 1) b[pos++] = t[--n];
    b[pos] = 0;
    return pos;
}

static int app_and_copy(char* out, int cap, const char* s) {
    int pos = p_app_s(out, cap, 0, s);
    return pos;
}

static int self_pid(void) {
    if (g_self_pid > 0) return g_self_pid;
    return sched_current_pid();
}

// ---- 内容生成 ----

static int gen_cpuinfo(char* out, int cap) {
    int pos = 0;
    int cores = g_p_cpu_count > 0 ? g_p_cpu_count : 1;
    for (int c = 0; c < cores; c++) {
        pos = p_app_s(out, cap, pos, "processor\t: ");   pos = p_app_u64(out, cap, pos, (uint64_t)c); pos = p_app_s(out, cap, pos, "\n");
        pos = p_app_s(out, cap, pos, "vendor_id\t: GenuineIntel\n");
        pos = p_app_s(out, cap, pos, "cpu family\t: 6\n");
        pos = p_app_s(out, cap, pos, "model\t\t: 142\n");
        pos = p_app_s(out, cap, pos, "model name\t: FSOS Virtual CPU @ 2.00GHz\n");
        pos = p_app_s(out, cap, pos, "stepping\t: 10\n");
        pos = p_app_s(out, cap, pos, "cpu MHz\t\t: 2000.000\n");
        pos = p_app_s(out, cap, pos, "cache size\t: 8192 KB\n");
        pos = p_app_s(out, cap, pos, "physical id\t: 0\n");
        pos = p_app_s(out, cap, pos, "siblings\t: "); pos = p_app_u64(out, cap, pos, (uint64_t)cores); pos = p_app_s(out, cap, pos, "\n");
        pos = p_app_s(out, cap, pos, "core id\t\t: "); pos = p_app_u64(out, cap, pos, (uint64_t)c);      pos = p_app_s(out, cap, pos, "\n");
        pos = p_app_s(out, cap, pos, "cpu cores\t: "); pos = p_app_u64(out, cap, pos, (uint64_t)cores); pos = p_app_s(out, cap, pos, "\n");
        pos = p_app_s(out, cap, pos, "flags\t\t: fpu vme de pse tsc msr pae mce cx8 apic sep pge mca cmov pat pse36 clflush mmx fxsr sse sse2 ss ht syscall nx lm\n");
        pos = p_app_s(out, cap, pos, "\n");
    }
    return pos;
}

static int gen_selfcheck(char* out, int cap) {
    return (int)selftest_export(out, (size_t)cap);
}

static int gen_meminfo(char* out, int cap) {
    uint64_t total = pmm_total_frames() * 4;      /* 4KB/帧, kB */
    uint64_t free_kb = pmm_free_frames() * 4;
    uint64_t avail = free_kb;
    uint64_t slab = kheap_used() / 1024;
    uint64_t pt = paging_table_bytes() / 1024;
    int pos = 0;
    pos = p_app_s(out, cap, pos, "MemTotal:       "); pos = p_app_u64(out, cap, pos, total); pos = p_app_s(out, cap, pos, " kB\n");
    pos = p_app_s(out, cap, pos, "MemFree:        "); pos = p_app_u64(out, cap, pos, free_kb); pos = p_app_s(out, cap, pos, " kB\n");
    pos = p_app_s(out, cap, pos, "MemAvailable:   "); pos = p_app_u64(out, cap, pos, avail); pos = p_app_s(out, cap, pos, " kB\n");
    pos = p_app_s(out, cap, pos, "Buffers:        0 kB\n");
    pos = p_app_s(out, cap, pos, "Cached:         0 kB\n");
    pos = p_app_s(out, cap, pos, "SwapTotal:      0 kB\n");
    pos = p_app_s(out, cap, pos, "SwapFree:       0 kB\n");
    pos = p_app_s(out, cap, pos, "Slab:           "); pos = p_app_u64(out, cap, pos, slab); pos = p_app_s(out, cap, pos, " kB\n");
    pos = p_app_s(out, cap, pos, "PageTables:     "); pos = p_app_u64(out, cap, pos, pt); pos = p_app_s(out, cap, pos, " kB\n");
    pos = p_app_s(out, cap, pos, "MemWatermark:   "); pos = p_app_u64(out, cap, pos, mm_watermark_frames() * 4); pos = p_app_s(out, cap, pos, " kB\n");
    pos = p_app_s(out, cap, pos, "MemOOM:         "); pos = p_app_u64(out, cap, pos, mm_oom_count()); pos = p_app_s(out, cap, pos, "\n");
    return pos;
}

static int gen_drivers(char* out, int cap) {
    int pos = 0;
    for (int i = 0; i < drv_count() && pos < cap; i++) {
        const driver_t* d = drv_get(i);
        if (!d) break;
        pos = p_app_s(out, cap, pos, "name=");
        pos = p_app_s(out, cap, pos, d->name ? d->name : "?");
        pos = p_app_s(out, cap, pos, " state=");
        pos = p_app_s(out, cap, pos, drv_state_str((drv_state_t)d->state));
        pos = p_app_s(out, cap, pos, " err=");
        if (d->err < 0) {
            pos = p_app_s(out, cap, pos, "-");
            pos = p_app_u64(out, cap, pos, (uint64_t)(-(int)d->err));
        } else {
            pos = p_app_u64(out, cap, pos, (uint64_t)d->err);
        }
        pos = p_app_s(out, cap, pos, " init_ms=");
        pos = p_app_u64(out, cap, pos, d->init_ms);
        pos = p_app_s(out, cap, pos, "\n");
    }
    return pos;
}

static int gen_syscall_profile(char* out, int cap) {
    return syscall_stat_export(out, cap);
}

static int gen_trace(char* out, int cap) {
    return (int)trace_export(out, (size_t)cap);
}

static int gen_sched_diag(char* out, int cap) {
    uint32_t drift = 0;
    int has_drift = (sched_sleep_drift(&drift) == 0);
    int pos = 0;
    pos = p_app_s(out, cap, pos, "events=");
    pos = p_app_u64(out, cap, pos, (uint64_t)sched_starve_pending());
    pos = p_app_s(out, cap, pos, "\nlongest_wait_ms=");
    pos = p_app_u64(out, cap, pos, sched_longest_wait_ms());
    pos = p_app_s(out, cap, pos, "\nsleep_drift_permille=");
    pos = p_app_u64(out, cap, pos, has_drift ? drift : 0);
    pos = p_app_s(out, cap, pos, "\n");
    return pos;
}

static int gen_kallsyms(char* out, int cap) {
    if (!kptr_privileged() && kptr_restrict() >= 2) return -1;   /* -EPERM */
    extern void paging_init(void);
    extern uint64_t sched_tick_isr(uint64_t rsp);
    struct { const char* name; uint64_t addr; } syms[2] = {
        {"paging_init", (uint64_t)(uintptr_t)&paging_init},
        {"sched_tick_isr", (uint64_t)(uintptr_t)&sched_tick_isr},
    };
    int pos = 0;
    for (int i = 0; i < 2; i++) {
        pos = p_app_u64(out, cap, pos, kptr_mask(syms[i].addr));
        pos = p_app_s(out, cap, pos, " T ");
        pos = p_app_s(out, cap, pos, syms[i].name);
        pos = p_app_s(out, cap, pos, "\n");
    }
    if (kptr_privileged()) syslog(SYSLOG_SECURITY, "kallsyms read by pid=0");
    return pos;
}

static int gen_mounts(char* out, int cap) {
    return vfs_mount_list(out, cap);
}

static int gen_kmsg(char* out, int cap) {
    int pos = 0, n = syslog_count();
    for (int i = 0; i < n && pos < cap; i++) {
        int level = 0; char line[SYSLOG_MSG_LEN + 1];
        if (syslog_read(i, &level, line, sizeof line) < 0) continue;
        pos = p_app_s(out, cap, pos, level == SYSLOG_SECURITY ? "SECU " : "INFO ");
        pos = p_app_s(out, cap, pos, line);
        pos = p_app_s(out, cap, pos, "\n");
    }
    return pos;
}

static int gen_stat(char* out, int cap) {
    int pos = 0;
    int cores = g_p_cpu_count > 0 ? g_p_cpu_count : 1;
    pos = p_app_s(out, cap, pos, "cpu  100 0 50 1000 0 0 0 0 0 0\n");
    for (int c = 0; c < cores; c++) {
        pos = p_app_s(out, cap, pos, "cpu"); pos = p_app_u64(out, cap, pos, (uint64_t)c);
        pos = p_app_s(out, cap, pos, " 25 0 12 250 0 0 0 0 0 0\n");
    }
    pos = p_app_s(out, cap, pos, "intr 0\nctxt 0\nbtime 0\nprocesses 1\nprocs_running 1\nprocs_blocked 0\n");
    return pos;
}

static int gen_version(char* out, int cap) {
    return app_and_copy(out, cap,
        "Linux version " PROCFS_OSRELEASE "-fsos (fsos@localhost) "
        "(gcc) #1 SMP PREEMPT x86_64 GNU/Linux\n");
}

static int gen_filesystems(char* out, int cap) {
    return app_and_copy(out, cap,
        "nodev\tsysfs\nnodev\tproc\nnodev\ttmpfs\nnodev\tdevtmpfs\n\text2\n");
}

static int gen_uptime(char* out, int cap) {
    int pos = p_app_s(out, cap, 0, "100.00 400.00\n");
    return pos;
}

static int gen_uuid(char* out, int cap) {
    g_uuid_seq = g_uuid_seq * 1103515245u + 12345u;
    uint32_t a = g_uuid_seq;
    uint32_t b = a ^ 0x9e3779b9u;
    uint32_t c = (a >> 7) | 0x40000000u;
    uint32_t d = (b >> 3) | 0x80000000u;
    int pos = 0;
    pos = app_hex(out, cap, pos, a, 8);              pos = p_app_s(out, cap, pos, "-");
    pos = app_hex(out, cap, pos, (b >> 16) & 0xFFFF, 4); pos = p_app_s(out, cap, pos, "-");
    pos = app_hex(out, cap, pos, c & 0xFFFF, 4);     pos = p_app_s(out, cap, pos, "-");
    pos = app_hex(out, cap, pos, d & 0xFFFF, 4);     pos = p_app_s(out, cap, pos, "-");
    pos = app_hex(out, cap, pos, b, 8);              pos = app_hex(out, cap, pos, a, 4);
    pos = p_app_s(out, cap, pos, "\n");
    return pos;
}

static int gen_maps(char* out, int cap) {
    int pos = 0;
    for (int i = 0; i < PROCFS_MAX_REGIONS; i++) {
        procfs_mem_region_t* r = &g_regions[i];
        if (!r->in_use) continue;
        pos = app_hex(out, cap, pos, r->start, 0);  pos = p_app_s(out, cap, pos, "-");
        pos = app_hex(out, cap, pos, r->end, 0);    pos = p_app_s(out, cap, pos, " ");
        pos = p_app_s(out, cap, pos, r->perms);       pos = p_app_s(out, cap, pos, " ");
        pos = app_hex(out, cap, pos, r->offset, 8); pos = p_app_s(out, cap, pos, " ");
        pos = p_app_s(out, cap, pos, r->dev);         pos = p_app_s(out, cap, pos, " ");
        pos = p_app_u64(out, cap, pos, (uint64_t)r->inode); pos = p_app_s(out, cap, pos, " ");
        if (r->path[0]) pos = p_app_s(out, cap, pos, r->path);
        pos = p_app_s(out, cap, pos, "\n");
    }
    return pos;
}

static int gen_pid_stat(char* out, int cap, int pid) {
    int pos = 0;
    pos = p_app_u64(out, cap, pos, (uint64_t)pid);
    pos = p_app_s(out, cap, pos, " (fsos) R ");
    pos = p_app_u64(out, cap, pos, (uint64_t)g_self_ppid);
    pos = p_app_s(out, cap, pos, " 0 0 0 0 0 ");
    pos = p_app_u64(out, cap, pos, perf_read(pid, PERF_MINFLT));
    pos = p_app_s(out, cap, pos, " 0 ");
    pos = p_app_u64(out, cap, pos, perf_read(pid, PERF_MAJFLT));
    pos = p_app_s(out, cap, pos, " 0 ");
    pos = p_app_u64(out, cap, pos, perf_read(pid, PERF_UTIME));
    pos = p_app_s(out, cap, pos, " ");
    pos = p_app_u64(out, cap, pos, perf_read(pid, PERF_STIME));
    pos = p_app_s(out, cap, pos, " 0 0 20 0 1 0 0 0 0\n");
    return pos;
}

static int gen_status(char* out, int cap, int pid) {
    int pos = 0;
    pos = p_app_s(out, cap, pos, "Name:\tfsos\n");
    pos = p_app_s(out, cap, pos, "State:\tR (running)\n");
    pos = p_app_s(out, cap, pos, "Tgid:\t"); pos = p_app_u64(out, cap, pos, (uint64_t)pid); pos = p_app_s(out, cap, pos, "\n");
    pos = p_app_s(out, cap, pos, "Pid:\t");  pos = p_app_u64(out, cap, pos, (uint64_t)pid); pos = p_app_s(out, cap, pos, "\n");
    pos = p_app_s(out, cap, pos, "PPid:\t"); pos = p_app_u64(out, cap, pos, (uint64_t)g_self_ppid); pos = p_app_s(out, cap, pos, "\n");
    pos = p_app_s(out, cap, pos, "Uid:\t0\t0\t0\t0\nGid:\t0\t0\t0\t0\n");
    pos = p_app_s(out, cap, pos, "Threads:\t1\n");
    return pos;
}

static int gen_self_file(const char* sub, int pid, char* out, int cap) {
    if (strcmp(sub, "exe") == 0) {
        if (pid == self_pid()) return app_and_copy(out, cap, g_self_exe);
        return app_and_copy(out, cap, "");
    }
    if (strcmp(sub, "maps") == 0)   return gen_maps(out, cap);
    if (strcmp(sub, "stat") == 0)   return gen_pid_stat(out, cap, pid);
    if (strcmp(sub, "status") == 0) return gen_status(out, cap, pid);
    if (strcmp(sub, "cmdline") == 0) {
        if (pid == self_pid()) return app_and_copy(out, cap, g_self_exe);
        return app_and_copy(out, cap, "");
    }
    if (strcmp(sub, "environ") == 0) return app_and_copy(out, cap, "");
    if (strcmp(sub, "auxv") == 0)    return app_and_copy(out, cap, "");
    if (strcmp(sub, "cwd") == 0) {
        if (pid == self_pid()) return app_and_copy(out, cap, g_self_cwd);
        return app_and_copy(out, cap, "/");
    }
    if (strcmp(sub, "fd") == 0 || strcmp(sub, "fd/") == 0)
        return app_and_copy(out, cap, "0\n1\n2\n");
    if (strcmp(sub, "task") == 0 || strcmp(sub, "task/") == 0) {
        int pos = p_app_u64(out, cap, 0, (uint64_t)pid); pos = p_app_s(out, cap, pos, "\n"); return pos;
    }
    return -2;
}

int procfs_generate(const char* path, char* out, int cap) {
    if (!path || !out || cap <= 0) return -2;
    if (!p_starts(path, "/proc/")) return -2;
    const char* p = path + 6;

    if (strcmp(p, "cpuinfo") == 0)     return gen_cpuinfo(out, cap);
    if (strcmp(p, "meminfo") == 0)     return gen_meminfo(out, cap);
    if (strcmp(p, "selfcheck") == 0)   return gen_selfcheck(out, cap);
    if (strcmp(p, "stat") == 0)        return gen_stat(out, cap);
    if (strcmp(p, "kmsg") == 0)        return gen_kmsg(out, cap);
    if (strcmp(p, "syscall_profile") == 0) return gen_syscall_profile(out, cap);
    if (strcmp(p, "trace") == 0)       return gen_trace(out, cap);
    if (strcmp(p, "sched_diag") == 0)  return gen_sched_diag(out, cap);
    if (strcmp(p, "kallsyms") == 0)    return gen_kallsyms(out, cap);
    if (strcmp(p, "mounts") == 0)      return gen_mounts(out, cap);
    if (strcmp(p, "drivers") == 0)     return gen_drivers(out, cap);
    if (strcmp(p, "version") == 0)     return gen_version(out, cap);
    if (strcmp(p, "filesystems") == 0) return gen_filesystems(out, cap);
    if (strcmp(p, "uptime") == 0)      return gen_uptime(out, cap);
    if (strcmp(p, "ports") == 0)       return port_diag_generate(out, cap);   /* P0.7 */

    if (p_starts(p, "sys/kernel/")) {
        const char* k = p + 11;
        if (strcmp(k, "hostname") == 0)  return app_and_copy(out, cap, PROCFS_HOSTNAME "\n");
        if (strcmp(k, "osrelease") == 0) return app_and_copy(out, cap, PROCFS_OSRELEASE "\n");
        if (strcmp(k, "random/uuid") == 0) return gen_uuid(out, cap);
        return -2;
    }

    int pid;
    const char* sub;
    if (strcmp(p, "self") == 0) { pid = self_pid(); sub = ""; }
    else if (p_starts(p, "self/")) { pid = self_pid(); sub = p + 5; }
    else {
        int n = 0, i = 0, has = 0;
        while (p[i] >= '0' && p[i] <= '9') { n = n * 10 + (p[i] - '0'); i++; has = 1; }
        if (!has) return -2;
        pid = n;
        if (p[i] == 0) sub = "";
        else if (p[i] == '/') sub = p + i + 1;
        else return -2;
    }
    if (sub[0] == 0) return -2;   // 目录本身
    return gen_self_file(sub, pid, out, cap);
}

// ---- 句柄操作 ----

void procfs_init(void) {
    memset(g_p_handles, 0, sizeof(g_p_handles));
    procfs_clear_mem_regions();
}

void procfs_set_self(int pid, int ppid, const char* exe, const char* cwd) {
    g_self_pid = pid;
    g_self_ppid = ppid;
    if (exe) { int i = 0; for (; exe[i] && i < 127; i++) g_self_exe[i] = exe[i]; g_self_exe[i] = 0; }
    if (cwd) { int i = 0; for (; cwd[i] && i < PROCFS_PATH_MAX - 1; i++) g_self_cwd[i] = cwd[i]; g_self_cwd[i] = 0; }
}

void procfs_set_cpu_count(int n) {
    if (n < 1) n = 1;
    if (n > PROCFS_MAX_CPUS) n = PROCFS_MAX_CPUS;
    g_p_cpu_count = n;
}

void procfs_add_mem_region(uint64_t start, uint64_t end, const char* perms,
                           uint64_t offset, const char* dev, int inode,
                           const char* path) {
    for (int i = 0; i < PROCFS_MAX_REGIONS; i++) {
        if (g_regions[i].in_use) continue;
        procfs_mem_region_t* r = &g_regions[i];
        r->in_use = 1;
        r->start = start;
        r->end = end;
        r->offset = offset;
        r->inode = inode;
        int j = 0;
        if (perms) for (; perms[j] && j < 7; j++) r->perms[j] = perms[j];
        r->perms[j] = 0;
        j = 0;
        if (dev) for (; dev[j] && j < 7; j++) r->dev[j] = dev[j];
        r->dev[j] = 0;
        j = 0;
        if (path) for (; path[j] && j < 127; j++) r->path[j] = path[j];
        r->path[j] = 0;
        g_region_count++;
        return;
    }
}

void procfs_clear_mem_regions(void) {
    memset(g_regions, 0, sizeof(g_regions));
    g_region_count = 0;
}

int procfs_open(const char* path) {
    if (!path) return -1;
    char tmp[PROCFS_BUF_SIZE];
    int n = procfs_generate(path, tmp, PROCFS_BUF_SIZE);
    if (n < 0) return -1;
    for (int i = 0; i < PROCFS_MAX_HANDLES; i++) {
        if (g_p_handles[i].in_use) continue;
        procfs_handle_t* h = &g_p_handles[i];
        h->in_use = 1;
        h->read_pos = 0;
        h->content_len = n;
        int j = 0;
        for (; path[j] && j < PROCFS_PATH_MAX - 1; j++) h->path[j] = path[j];
        h->path[j] = 0;
        memcpy(h->content, tmp, (size_t)n);
        return i;
    }
    return -1;
}

int procfs_read(int h, void* buf, int len) {
    if (h < 0 || h >= PROCFS_MAX_HANDLES || !g_p_handles[h].in_use) return -1;
    if (!buf || len <= 0) return -1;
    procfs_handle_t* ph = &g_p_handles[h];
    int remain = ph->content_len - ph->read_pos;
    if (remain <= 0) return 0;
    int n = (len < remain) ? len : remain;
    memcpy(buf, ph->content + ph->read_pos, (size_t)n);
    ph->read_pos += n;
    return n;
}

int procfs_close(int h) {
    if (h < 0 || h >= PROCFS_MAX_HANDLES || !g_p_handles[h].in_use) return -1;
    g_p_handles[h].in_use = 0;
    g_p_handles[h].read_pos = 0;
    g_p_handles[h].content_len = 0;
    return 0;
}

int procfs_getdents(int h, void* buf, int len) {
    (void)buf; (void)len;
    if (h < 0 || h >= PROCFS_MAX_HANDLES || !g_p_handles[h].in_use) return -1;
    return 0;
}

int procfs_is_proc_path(const char* path) {
    if (!path) return 0;
    return p_starts(path, "/proc/") || strcmp(path, "/proc") == 0;
}

void procfs_reset(void) {
    memset(g_p_handles, 0, sizeof(g_p_handles));
    procfs_clear_mem_regions();
    g_self_pid = 0;
    g_self_ppid = 0;
    g_p_cpu_count = 1;
    g_self_exe[0] = 0;
    g_self_cwd[0] = 0;
    strcpy(g_self_exe, "/opt/chrome/chrome");
    strcpy(g_self_cwd, "/");
}

procfs_handle_t* procfs_handle(int h) {
    if (h < 0 || h >= PROCFS_MAX_HANDLES || !g_p_handles[h].in_use) return 0;
    return &g_p_handles[h];
}
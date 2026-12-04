import unittest
from test_gui_framework import run_c


PROC_STUBS = r'''
#include <stdarg.h>
#include "driver.h"
#include "diag_perf.h"
#include <stdint.h>
#include <stddef.h>
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
static int g_cur_pid = 1;
int sched_current_pid(void) { return g_cur_pid; }
static uint64_t g_mem_total = 256ull * 1024 * 1024;
static uint64_t g_mem_used  = 64ull * 1024 * 1024;
uint64_t phys_mem_total_bytes(void) { return g_mem_total; }
uint64_t phys_mem_used_bytes(void)  { return g_mem_used; }
static uint64_t g_free_frames = 49152;
uint64_t pmm_total_frames(void) { return 65536; }
uint64_t pmm_free_frames(void)  { return g_free_frames; }
uint64_t paging_table_bytes(void) { return 8192; }
static size_t g_heap_used = 1024;
size_t kheap_used(void) { return g_heap_used; }

uint64_t perf_read(int pid, perf_key_t key) { (void)pid; (void)key; return 0; }
uint64_t mm_watermark_frames(void) { return 0; }
uint64_t mm_oom_count(void) { return 0; }
static int g_sched_events = 0;
static uint32_t g_sched_longest = 0;
static uint32_t g_sched_drift = 0;
int sched_starve_pending(void) { return g_sched_events; }
uint32_t sched_longest_wait_ms(void) { return g_sched_longest; }
int sched_sleep_drift(uint32_t* permille) { if (permille) *permille = g_sched_drift; return 0; }
size_t trace_export(char* buf, size_t cap) { if (buf && cap) buf[0] = 0; return 0; }
uint64_t kptr_mask(uint64_t addr) { return addr; }
int kptr_restrict(void) { return 0; }
int kptr_privileged(void) { return 1; }
void paging_init(void) { }
uint64_t sched_tick_isr(uint64_t rsp) { (void)rsp; return 0; }
int vfs_mount_list(char* out, int cap) { if (out && cap) out[0] = 0; return 0; }

int syslog_count(void) { return 0; }
int syslog_read(int idx, int* level, char* buf, int bufsz) {
    (void)idx; (void)level; (void)buf; (void)bufsz; return -1;
}
int syscall_stat_export(char* buf, int cap) { if (buf && cap > 0) buf[0] = 0; return 0; }
int drv_count(void) { return 0; }
driver_t* drv_get(int i) { (void)i; return 0; }
const char* drv_state_str(drv_state_t state) { (void)state; return "unknown"; }
size_t selftest_export(char* buf, size_t cap) {
    const char* s = "[selftest] name=memtopo status=ok reason=ok "
                    "[selftest] name=paging status=ok reason=ok "
                    "[selftest] name=irq status=ok reason=ok "
                    "[selftest] name=timer status=skip reason=timeout "
                    "[selftest] name=kheap status=ok reason=ok "
                    "[selftest] name=drivers status=ok reason=ok "
                    "[selftest] name=fsmount status=ok reason=ok";
    size_t n = 0;
    while (s[n] && n + 1 < cap) { buf[n] = s[n]; n++; }
    buf[n] = 0;
    return n;
}
'''


class TestProcfs(unittest.TestCase):
    def test_self_maps_format(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    procfs_set_self(7, 1, "/opt/chrome/chrome", "/");
    procfs_add_mem_region(0x20000000, 0x20021000, "r-xp", 0, "08:01", 100, "/opt/chrome/chrome");
    procfs_add_mem_region(0x30000000, 0x30010000, "rw-p", 0x1000, "00:00", 0, "[heap]");
    char buf[PROCFS_BUF_SIZE];
    int n = procfs_generate("/proc/self/maps", buf, sizeof(buf));
    assert(n > 0);
    assert(strstr(buf, "20000000-20021000 r-xp 00000000 08:01 100 /opt/chrome/chrome") != 0);
    assert(strstr(buf, "30000000-30010000 rw-p 00001000 00:00 0 [heap]") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_cpuinfo_multicore(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    procfs_set_cpu_count(2);
    char buf[PROCFS_BUF_SIZE];
    int n = procfs_generate("/proc/cpuinfo", buf, sizeof(buf));
    assert(n > 0);
    int count = 0;
    const char* q = buf;
    while ((q = strstr(q, "processor")) != 0) { count++; q++; }
    assert(count == 2);
    assert(strstr(buf, "model name\t: ") != 0);
    assert(strstr(buf, "cpu cores\t: 2") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_self_exe_symlink(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    procfs_set_self(5, 1, "/opt/chrome/chrome", "/home");
    char buf[PROCFS_BUF_SIZE];
    int n = procfs_generate("/proc/self/exe", buf, sizeof(buf));
    assert(n > 0);
    assert(strcmp(buf, "/opt/chrome/chrome") == 0);
    n = procfs_generate("/proc/self/cwd", buf, sizeof(buf));
    assert(strcmp(buf, "/home") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_meminfo_realtime(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    char buf[PROCFS_BUF_SIZE];
    g_mem_used = 64ull * 1024 * 1024;
    int n1 = procfs_generate("/proc/meminfo", buf, sizeof(buf));
    assert(n1 > 0);
    assert(strstr(buf, "MemTotal:       262144 kB") != 0);
    assert(strstr(buf, "MemFree:        196608 kB") != 0);
    assert(strstr(buf, "Slab:           1 kB") != 0);
    assert(strstr(buf, "PageTables:     8 kB") != 0);
    assert(strstr(buf, "MemWatermark:   0 kB") != 0);
    assert(strstr(buf, "MemOOM:         0") != 0);
    g_free_frames = 32768;
    int n2 = procfs_generate("/proc/meminfo", buf, sizeof(buf));
    assert(n2 > 0);
    assert(strstr(buf, "MemFree:        131072 kB") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_meminfo_1000_frames(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    char buf[PROCFS_BUF_SIZE];
    g_free_frames = 49152;
    int n1 = procfs_generate("/proc/meminfo", buf, sizeof(buf));
    assert(n1 > 0);
    assert(strstr(buf, "MemTotal:       262144 kB") != 0);
    assert(strstr(buf, "MemFree:        196608 kB") != 0);
    g_free_frames -= 1000;
    int n2 = procfs_generate("/proc/meminfo", buf, sizeof(buf));
    assert(n2 > 0);
    assert(strstr(buf, "MemFree:        192608 kB") != 0);
    assert(strstr(buf, "PageTables:     8 kB") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_self_isolation(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    procfs_set_self(7, 1, "/opt/chrome/chrome", "/");
    char buf[PROCFS_BUF_SIZE];
    procfs_generate("/proc/self/status", buf, sizeof(buf));
    assert(strstr(buf, "Pid:\t7") != 0);
    procfs_generate("/proc/999/status", buf, sizeof(buf));
    assert(strstr(buf, "Pid:\t999") != 0);
    procfs_generate("/proc/self/exe", buf, sizeof(buf));
    assert(strcmp(buf, "/opt/chrome/chrome") == 0);
    procfs_generate("/proc/999/exe", buf, sizeof(buf));
    assert(strcmp(buf, "") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_open_read_close(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    procfs_set_self(3, 1, "/opt/chrome/chrome", "/");
    int h = procfs_open("/proc/version");
    assert(h >= 0);
    char buf[128];
    int n = procfs_read(h, buf, 127);
    assert(n > 0);
    buf[n] = 0;
    assert(strstr(buf, "Linux version") != 0);
    int n2 = procfs_read(h, buf, 127);
    assert(n2 == 0);
    assert(procfs_close(h) == 0);
    assert(procfs_read(h, buf, 127) == -1);
    return 0;
}
''', [], stub_gfx=True)

    def test_unknown_path(self):
        run_c(r'''
#include <assert.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    char buf[128];
    assert(procfs_generate("/proc/nonexistent", buf, sizeof(buf)) == -2);
    assert(procfs_generate("/etc/passwd", buf, sizeof(buf)) == -2);
    assert(procfs_open("/proc/nonexistent") == -1);
    assert(procfs_is_proc_path("/proc/cpuinfo") == 1);
    assert(procfs_is_proc_path("/dev/null") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_sys_kernel_and_misc(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    char buf[PROCFS_BUF_SIZE];
    int n = procfs_generate("/proc/sys/kernel/hostname", buf, sizeof(buf));
    assert(n > 0 && strstr(buf, "fsos") != 0);
    n = procfs_generate("/proc/sys/kernel/osrelease", buf, sizeof(buf));
    assert(n > 0 && strcmp(buf, "0.2\n") == 0);
    n = procfs_generate("/proc/sys/kernel/random/uuid", buf, sizeof(buf));
    assert(n > 0 && strstr(buf, "-") != 0);
    n = procfs_generate("/proc/filesystems", buf, sizeof(buf));
    assert(n > 0 && strstr(buf, "proc") != 0);
    n = procfs_generate("/proc/self/fd", buf, sizeof(buf));
    assert(n > 0 && strstr(buf, "0") != 0);
    return 0;
}
''', [], stub_gfx=True)


    def test_selfcheck_matches_serial(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    procfs_reset();
    char buf[PROCFS_BUF_SIZE];
    int n = procfs_generate("/proc/selfcheck", buf, sizeof(buf));
    assert(n > 0);
    int rows = 0;
    for (const char* p = buf; (p = strstr(p, "[selftest] ")); p += 11) rows++;
    assert(rows == 7);
    assert(strstr(buf, "name=memtopo") != 0);
    assert(strstr(buf, "name=fsmount") != 0);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
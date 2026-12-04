import unittest
from pathlib import Path
from test_gui_framework import run_c


B3_INT_STUBS = r'''
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "filesys.h"
#include "layout.h"
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void* kmalloc(size_t n) { return malloc(n); }
void  kfree(void* p) { free(p); }
int sched_current_pid(void) { return 1; }
uint64_t phys_mem_total_bytes(void) { return 256ull * 1024 * 1024; }
uint64_t phys_mem_used_bytes(void)  { return 96ull * 1024 * 1024; }

int fs_list_in(uint32_t d, char names[][FS_NAME_SZ], uint8_t types[], int max) {
    if (d == LBA_FS_DIR) {
        const char* tops[] = {"bin","etc","home","tmp","var","usr","proc","dev","sys"};
        int n = 9; if (n > max) n = max;
        for (int i = 0; i < n; i++) { strcpy(names[i], tops[i]); types[i] = FS_TYPE_DIR; }
        return n;
    }
    (void)names; (void)types; (void)max;
    return 0;
}
int fs_mkdir(uint32_t d, const char* n) { (void)d; (void)n; return 0; }
uint32_t fs_subdir_lba(uint32_t d, const char* n) { (void)d; (void)n; return 0x1000; }
int fs_read_in(uint32_t d, const char* n, char* b, int c) { (void)d;(void)n;(void)b;(void)c; return -1; }
int fs_read_any_in(uint32_t d, const char* n, char* b, int c) { (void)d;(void)n;(void)b;(void)c; return -1; }
int fs_write_in(uint32_t d, const char* n, const char* b) { (void)d;(void)n;(void)b; return 0; }
int fs_write_bin_in(uint32_t d, const char* n, const char* b, int len) { (void)d;(void)n;(void)b;(void)len; return 0; }
int fs_remove_in(uint32_t d, const char* n) { (void)d;(void)n; return 0; }
int fs_rename_in(uint32_t d, const char* a, const char* b) { (void)d;(void)a;(void)b; return 0; }
int fs_rmdir(uint32_t d, const char* n) { (void)d;(void)n; return 0; }
int fs_size_in(uint32_t d, const char* n) { (void)d;(void)n; return 0; }
''' + Path(__file__).with_name('random_hardware_stubs.inc').read_text(encoding='utf-8') + Path(__file__).with_name('k0_procfs_stubs.inc').read_text(encoding='utf-8')

B3_MODULES = r'''
#include "procfs.c"
#include "sysfs.c"
#include "devfs.c"
#include "vfs.c"
'''


class TestB3ProcIntegration(unittest.TestCase):
    def test_chrome_proc_sys_dev_reads(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "vfs.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
''' + B3_INT_STUBS + B3_MODULES + r'''
static int read_all(int fd, char* out, int cap) {
    int total = 0;
    while (total < cap - 1) {
        int n = (int)vfs_read(fd, out + total, cap - 1 - total);
        if (n <= 0) break;
        total += n;
    }
    out[total] = 0;
    return total;
}
int main(void){
    procfs_reset(); sysfs_reset();
    sysfs_set_cpu_count(4);
    sysfs_set_cpu_mhz(2000);
    procfs_set_self(1, 0, "/opt/chrome/chrome", "/");
    procfs_add_mem_region(0x20000000, 0x20021000, "r-xp", 0, "08:01", 100, "/opt/chrome/chrome");
    procfs_add_mem_region(0x30000000, 0x30010000, "rw-p", 0x1000, "00:00", 0, "[heap]");
    vfs_init();

    char buf[4096];
    int fd, n;

    fd = vfs_open("/", "/proc/self/maps", VFS_O_RDONLY, 0); assert(fd >= 0);
    n = read_all(fd, buf, sizeof(buf)); assert(n > 0);
    assert(strstr(buf, "r-xp") != 0 && strstr(buf, "/opt/chrome/chrome") != 0);
    vfs_close(fd);

    fd = vfs_open("/", "/proc/cpuinfo", VFS_O_RDONLY, 0); assert(fd >= 0);
    n = read_all(fd, buf, sizeof(buf)); assert(n > 0);
    assert(strstr(buf, "processor") != 0 && strstr(buf, "model name") != 0);
    vfs_close(fd);

    fd = vfs_open("/", "/proc/meminfo", VFS_O_RDONLY, 0); assert(fd >= 0);
    n = read_all(fd, buf, sizeof(buf)); assert(n > 0);
    assert(strstr(buf, "MemTotal:") != 0 && strstr(buf, "MemFree:") != 0);
    vfs_close(fd);

    fd = vfs_open("/", "/sys/devices/system/cpu/online", VFS_O_RDONLY, 0); assert(fd >= 0);
    n = read_all(fd, buf, sizeof(buf)); assert(n > 0);
    assert(strcmp(buf, "0-3\n") == 0);
    vfs_close(fd);

    fd = vfs_open("/", "/dev/urandom", VFS_O_RDONLY, 0); assert(fd >= 0);
    memset(buf, 0, 64);
    n = (int)vfs_read(fd, buf, 64); assert(n == 64);
    int nz = 0; for (int i = 0; i < 64; i++) if (buf[i]) nz++;
    assert(nz > 16);
    vfs_close(fd);
    return 0;
}
''', [], stub_gfx=True)

    def test_urandom_large_transfer_and_failure_forwarding(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "vfs.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
''' + B3_INT_STUBS + B3_MODULES + r'''
static unsigned char g_big[1 << 20];
int main(void){
    procfs_reset(); sysfs_reset();
    vfs_init();
    int fd = vfs_open("/", "/dev/urandom", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    int total = 0;
    while (total < (int)sizeof(g_big)) {
        int n = (int)vfs_read(fd, g_big + total, (int)sizeof(g_big) - total);
        if (n <= 0) break;
        total += n;
    }
    assert(total == (int)sizeof(g_big));
    assert(test_rng_successes == sizeof(g_big) / 8);
    test_rng_features = 0;
    assert((int64_t)vfs_read(fd, g_big, 32) == -38);
    test_rng_features = 3; test_rng_limit = test_rng_successes;
    assert((int64_t)vfs_read(fd, g_big, 32) == -11);
    vfs_close(fd);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()

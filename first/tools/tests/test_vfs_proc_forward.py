import unittest
from pathlib import Path
from test_gui_framework import run_c


VFS_STUBS = r'''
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
uint64_t phys_mem_used_bytes(void)  { return 64ull * 1024 * 1024; }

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


class TestVfsProcForward(unittest.TestCase):
    def test_proc_and_sys_forward(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "vfs.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
''' + VFS_STUBS + r'''
#include "procfs.c"
#include "sysfs.c"
#include "devfs.c"
#include "vfs.c"
int main(void){
    procfs_reset(); sysfs_reset();
    sysfs_set_cpu_count(4);
    procfs_set_self(1, 0, "/opt/chrome/chrome", "/");
    procfs_add_mem_region(0x20000000, 0x20021000, "r-xp", 0, "08:01", 100, "/opt/chrome/chrome");
    vfs_init();

    char buf[512];
    int fd = vfs_open("/", "/proc/version", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    int n = vfs_read(fd, buf, sizeof(buf) - 1);
    assert(n > 0); buf[n] = 0;
    assert(strstr(buf, "Linux version") != 0);
    assert(vfs_close(fd) == 0);

    fd = vfs_open("/", "/proc/self/maps", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    n = vfs_read(fd, buf, sizeof(buf) - 1); buf[n] = 0;
    assert(strstr(buf, "/opt/chrome/chrome") != 0);
    assert(vfs_close(fd) == 0);

    fd = vfs_open("/", "/sys/devices/system/cpu/online", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    n = vfs_read(fd, buf, sizeof(buf) - 1); buf[n] = 0;
    assert(strcmp(buf, "0-3\n") == 0);
    assert(vfs_close(fd) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_dev_forward(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "vfs.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
''' + VFS_STUBS + r'''
#include "procfs.c"
#include "sysfs.c"
#include "devfs.c"
#include "vfs.c"
int main(void){
    procfs_reset(); sysfs_reset();
    vfs_init();
    char buf[64];
    int fd = vfs_open("/", "/dev/zero", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    memset(buf, 0xFF, 32);
    int n = vfs_read(fd, buf, 32);
    assert(n == 32);
    for (int i = 0; i < 32; i++) assert(buf[i] == 0);
    assert(vfs_close(fd) == 0);

    fd = vfs_open("/", "/dev/urandom", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    n = vfs_read(fd, buf, 32);
    assert(n == 32);
    assert(vfs_close(fd) == 0);

    fd = vfs_open("/", "/dev/null", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    assert(vfs_read(fd, buf, 32) == 0);
    assert(vfs_write(fd, "abc", 3) == 3);
    assert(vfs_close(fd) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_virtual_write_denied(self):
        run_c(r'''
#include <assert.h>
#include "vfs.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
''' + VFS_STUBS + r'''
#include "procfs.c"
#include "sysfs.c"
#include "devfs.c"
#include "vfs.c"
int main(void){
    procfs_reset(); sysfs_reset();
    vfs_init();
    int fd = vfs_open("/", "/proc/version", VFS_O_RDONLY, 0);
    assert(fd >= 0);
    assert(vfs_write(fd, "x", 1) == VFS_EACCES);
    assert(vfs_close(fd) == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_unknown_paths(self):
        run_c(r'''
#include <assert.h>
#include "vfs.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
''' + VFS_STUBS + r'''
#include "procfs.c"
#include "sysfs.c"
#include "devfs.c"
#include "vfs.c"
int main(void){
    procfs_reset(); sysfs_reset();
    vfs_init();
    assert(vfs_open("/", "/proc/nonexistent", VFS_O_RDONLY, 0) == VFS_ENOENT);
    assert(vfs_open("/", "/no/such/file", VFS_O_RDONLY, 0) == VFS_ENOENT);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()

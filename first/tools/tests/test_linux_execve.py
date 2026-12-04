"""chrome_browser_complete T1.8/T1.9: 大 blob 装载 + LD_LIBRARY_PATH 解析测试."""
import shutil
import unittest

from test_gui_framework import run_c


LD_STUBS = r'''
#include <stdarg.h>
#include "linux_elf_loader.h"
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
int linux_blob_exists(const char* path) { (void)path; return 1; }
int linux_blob_open(const char* path, linux_blob_t* out) { (void)path; (void)out; return -2; }
void linux_blob_close(linux_blob_t* b) { (void)b; }
uint64_t linux_blob_size(const linux_blob_t* b) { (void)b; return 0; }
int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* out) { (void)b; (void)out; return -1; }
int linux_elf_map_segments(linux_blob_t* b, const linux_elf_info_t* info,
                           uint64_t base, uint64_t* out_entry) {
    (void)b; (void)info; (void)base; (void)out_entry; return -1;
}
'''

BLOB_STUBS = r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "linux_blob.h"

#define LINUX_ELF_HOST

void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
#define DISK_BASE 30000
static uint8_t g_disk[4 * 1024 * 1024];
int ata_read_sectors(uint32_t lba, uint8_t count, void* buf) {
    uint32_t off = (lba - DISK_BASE) * 512u;
    for (int i = 0; i < (int)count * 512; i++) ((uint8_t*)buf)[i] = g_disk[off + i];
    return 0;
}
int vfs_open(const char* cwd, const char* path, int flags, int mode) { (void)cwd;(void)path;(void)flags;(void)mode; return -2; }
int vfs_close(int ofd) { (void)ofd; return 0; }
off_t vfs_lseek(int ofd, off_t off, int whence) { (void)ofd;(void)whence; return off; }
ssize_t vfs_read(int ofd, void* buf, size_t len) { (void)ofd;(void)buf;(void)len; return 0; }
int vfs_stat(const char* cwd, const char* path, vfs_stat_t* st) { (void)cwd;(void)path;(void)st; return -2; }

static uint8_t g_phys[32 * 1024 * 1024];
static uint64_t g_next_pa = 0x100000;
static struct { uint64_t v, p; } g_map[8192];
static int g_map_n;
uint64_t pmm_alloc_frame(void) { uint64_t pa = g_next_pa; g_next_pa += 0x1000; return pa; }
void pmm_free_frame(uint64_t pa) { (void)pa; }
int paging_map_4k(uint64_t v, uint64_t p, uint64_t f) { (void)f; g_map[g_map_n].v = v; g_map[g_map_n].p = p; g_map_n++; return 0; }
/* W^X 两遍加载用 paging_query 取回刚映射页的物理地址; 用 g_map 真实回查。 */
int64_t paging_query(uint64_t v, uint64_t* flags) {
    for (int i = 0; i < g_map_n; i++)
        if (g_map[i].v <= v && v < g_map[i].v + 0x1000) {
            if (flags) *flags = 0;
            return g_map[i].p + (v - g_map[i].v);
        }
    return -1;
}
static uint64_t xlate(uint64_t v) {
    for (int i = 0; i < g_map_n; i++)
        if (g_map[i].v <= v && v < g_map[i].v + 0x1000) return g_map[i].p + (v - g_map[i].v);
    return 0;
}
void* elf_host_ptr(uint64_t v) { return g_phys + xlate(v); }
void* kmalloc(size_t n) { static uint8_t buf[1 << 16]; (void)n; return buf; }
void kfree(void* p) { (void)p; }

#include "linux_blob.c"
#include "linux_elf_loader.c"

static void wr16(uint8_t* p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void wr32(uint8_t* p, uint32_t v) { for (int i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8)); }
static void wr64(uint8_t* p, uint64_t v) { for (int i=0;i<8;i++) p[i]=(uint8_t)(v>>(i*8)); }

static void build_big_elf(uint64_t seg_filesz) {
    memset(g_disk, 0, sizeof(g_disk));
    uint8_t* e = g_disk;
    e[0]=0x7F; e[1]='E'; e[2]='L'; e[3]='F';
    e[4]=2; e[5]=1; e[6]=1;
    wr16(e+16, 3); wr16(e+18, 62); wr32(e+20, 1);
    wr64(e+24, 0x1000); wr64(e+32, 64);
    wr16(e+52, 64); wr16(e+54, 56); wr16(e+56, 1);
    uint8_t* p0 = g_disk + 64;
    wr32(p0+0, 1); wr32(p0+4, 5);
    wr64(p0+8, 0x1000); wr64(p0+16, 0x1000);
    wr64(p0+32, seg_filesz); wr64(p0+40, seg_filesz); wr64(p0+48, 0x1000);
    for (uint64_t i = 0; i < seg_filesz; i++) g_disk[0x1000 + i] = (uint8_t)((i * 3) & 0xFF);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestLinuxExecveArgv(unittest.TestCase):

    def test_ld_library_path_parsing(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_paths("/opt/chrome/libs:/usr/lib/x86_64-linux-gnu");
    assert(linux_ld_get_ctx()->search_count == 2);
    assert(strcmp(linux_ld_get_ctx()->search_paths[0], "/opt/chrome/libs/") == 0);
    assert(strcmp(linux_ld_get_ctx()->search_paths[1], "/usr/lib/x86_64-linux-gnu/") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ld_library_path_single(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_paths("/opt/chrome/libs");
    assert(linux_ld_get_ctx()->search_count == 1);
    assert(strcmp(linux_ld_get_ctx()->search_paths[0], "/opt/chrome/libs/") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ld_library_path_trailing_slash_preserved(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_paths("/opt/chrome/libs/");
    assert(linux_ld_get_ctx()->search_count == 1);
    assert(strcmp(linux_ld_get_ctx()->search_paths[0], "/opt/chrome/libs/") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ld_library_path_empty_segments_skipped(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_paths("::/opt/a::/opt/b:");
    assert(linux_ld_get_ctx()->search_count == 2);
    assert(strcmp(linux_ld_get_ctx()->search_paths[0], "/opt/a/") == 0);
    assert(strcmp(linux_ld_get_ctx()->search_paths[1], "/opt/b/") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_ld_library_path_null_safe(self):
        run_c(r'''
#include <assert.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_paths(0);
    assert(linux_ld_get_ctx()->search_count == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_big_blob_over_64k_loads(self):
        run_c(BLOB_STUBS + r'''
int main(void){
    build_big_elf(200*1024);
    linux_blob_t b;
    b.kind = LINUX_BLOB_DISK; b.size = 4*1024*1024; b.lba = DISK_BASE; b.ofd = -1;
    linux_elf_info_t info;
    assert(linux_elf_parse(&b, &info) == 0);
    uint64_t entry;
    assert(linux_elf_map_segments(&b, &info, 0x28000000, &entry) == 0);
    assert(entry == 0x28000000 + 0x1000);
    for (int i = 0; i < 200*1024; i += 4096) {
        uint8_t* dst = g_phys + xlate(0x28000000 + 0x1000 + i);
        assert(dst[0] == g_disk[0x1000 + i]);
    }
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
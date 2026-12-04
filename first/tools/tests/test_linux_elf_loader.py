"""chrome_browser_complete T1.2: ELF 分段流式装载器单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUBS = r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "linux_blob.h"

#define LINUX_ELF_HOST
#define FSOS_SERIAL_HOST 1   /* serial_debug_puts -> no-op ( ELFDBG 诊断 ) */

void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
#define DISK_BASE 30000
static uint8_t g_disk[1024 * 1024];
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

static uint8_t g_phys[8 * 1024 * 1024];
static uint64_t g_next_pa = 0x100000;
static struct { uint64_t v, p; } g_map[4096];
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

static void build_elf(uint64_t seg0_filesz, uint64_t seg0_memsz) {
    memset(g_disk, 0, sizeof(g_disk));
    uint8_t* e = g_disk;
    e[0]=0x7F; e[1]='E'; e[2]='L'; e[3]='F';
    e[4]=2; e[5]=1; e[6]=1;
    wr16(e+16, 3); wr16(e+18, 62); wr32(e+20, 1);
    wr64(e+24, 0x1000); wr64(e+32, 64);
    wr16(e+52, 64); wr16(e+54, 56); wr16(e+56, 2);
    uint8_t* p0 = g_disk + 64;
    wr32(p0+0, 1); wr32(p0+4, 5);
    wr64(p0+8, 0x1000); wr64(p0+16, 0x1000);
    wr64(p0+32, seg0_filesz); wr64(p0+40, seg0_memsz); wr64(p0+48, 0x1000);
    uint8_t* p1 = g_disk + 64 + 56;
    wr32(p1+0, 1); wr32(p1+4, 5);
    wr64(p1+8, 0); wr64(p1+16, 0);
    wr64(p1+32, 0x200); wr64(p1+40, 0x200); wr64(p1+48, 0x1000);
    for (uint64_t i = 0; i < seg0_filesz; i++) g_disk[0x1000 + i] = (uint8_t)((i * 7) & 0xFF);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestLinuxElfLoader(unittest.TestCase):

    def test_large_segment_crosses_64k_windows(self):
        run_c(STUBS + r'''
int main(void){
    build_elf(200*1024, 200*1024);
    linux_blob_t b;
    b.kind = LINUX_BLOB_DISK; b.size = 1024*1024; b.lba = DISK_BASE; b.ofd = -1;
    linux_elf_info_t info;
    assert(linux_elf_parse(&b, &info) == 0);
    assert(info.phnum == 2);
    assert(info.entry == 0x1000);
    uint64_t entry;
    assert(linux_elf_map_segments(&b, &info, 0x400000, &entry) == 0);
    assert(entry == 0x401000);
    for (int i = 0; i < 200*1024; i += 4096) {
        uint8_t* dst = g_phys + xlate(0x401000 + i);
        assert(dst[0] == g_disk[0x1000 + i]);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_bss_tail_zeroed(self):
        run_c(STUBS + r'''
int main(void){
    build_elf(0x100, 0x1000);
    linux_blob_t b;
    b.kind = LINUX_BLOB_DISK; b.size = 1024*1024; b.lba = DISK_BASE; b.ofd = -1;
    linux_elf_info_t info;
    assert(linux_elf_parse(&b, &info) == 0);
    uint64_t entry;
    assert(linux_elf_map_segments(&b, &info, 0x400000, &entry) == 0);
    for (int i = 0; i < 0x100; i++) assert(g_phys[xlate(0x401000 + i)] == g_disk[0x1000 + i]);
    for (int i = 0x100; i < 0x1000; i++) assert(g_phys[xlate(0x401000 + i)] == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_bad_magic_rejected(self):
        run_c(STUBS + r'''
int main(void){
    memset(g_disk, 0, 4096);
    linux_blob_t b;
    b.kind = LINUX_BLOB_DISK; b.size = 65536; b.lba = DISK_BASE; b.ofd = -1;
    linux_elf_info_t info;
    assert(linux_elf_parse(&b, &info) < 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_entry_absolute_address(self):
        run_c(STUBS + r'''
int main(void){
    build_elf(0x200, 0x200);
    linux_blob_t b;
    b.kind = LINUX_BLOB_DISK; b.size = 1024*1024; b.lba = DISK_BASE; b.ofd = -1;
    linux_elf_info_t info;
    assert(linux_elf_parse(&b, &info) == 0);
    uint64_t entry;
    assert(linux_elf_map_segments(&b, &info, 0x800000, &entry) == 0);
    assert(entry == 0x800000 + 0x1000);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
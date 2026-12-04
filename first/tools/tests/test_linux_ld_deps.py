"""chrome_browser_complete T1.5: 符号解析 linux_ld_resolve_symbol 单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUBS = r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "linux_ld.h"
#include "linux_elf_loader.h"

#define LINUX_LD_HOST

void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
int g_blob_ghost_missing = 0;
int linux_blob_exists(const char* path) {
    if (g_blob_ghost_missing && strstr(path, "Ghost")) return 0;
    return 1;
}
int linux_blob_open(const char* path, linux_blob_t* out) {
    (void)path; memset(out, 0, sizeof(*out)); return -2;
}
void linux_blob_close(linux_blob_t* b) { (void)b; }
uint64_t linux_blob_size(const linux_blob_t* b) { (void)b; return 0; }
int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* out) { (void)b; (void)out; return -1; }
int linux_elf_map_segments(linux_blob_t* b, const linux_elf_info_t* info,
                           uint64_t base, uint64_t* out_entry) {
    (void)b; (void)info; (void)base; (void)out_entry; return -1;
}
int g_ld_needed_mode = 0;

static uint8_t g_mem[1 << 20];
void ld_hook_mem_read(uint64_t vaddr, void* buf, int len) {
    uint8_t* d = (uint8_t*)buf;
    for (int i = 0; i < len; i++) d[i] = g_mem[vaddr + i];
}
void ld_hook_mem_write(uint64_t vaddr, const void* buf, int len) {
    const uint8_t* s = (const uint8_t*)buf;
    for (int i = 0; i < len; i++) g_mem[vaddr + i] = s[i];
}
static void wr32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8));
}
static void wr64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (i * 8));
}
static void wr16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}

#include "linux_ld.c"

#define STRTAB_VADDR  0x10000u
#define SYMTAB_VADDR  0x20000u
#define DEP_BASE      0x400000u

static void setup_object(void) {
    memset(g_mem, 0, sizeof(g_mem));
    uint8_t* strtab = g_mem + STRTAB_VADDR;
    strtab[0] = 0;
    strcpy((char*)strtab + 1, "foo");
    strcpy((char*)strtab + 5, "weak_sym");
    strcpy((char*)strtab + 14, "bar");

    uint8_t* symtab = g_mem + SYMTAB_VADDR;
    memset(symtab, 0, LD_SYM_SIZE);
    uint8_t* s1 = symtab + LD_SYM_SIZE;
    wr32(s1 + 0, 1);
    s1[4] = 0x10;
    s1[5] = 0;
    wr16(s1 + 6, 1);
    wr64(s1 + 8, 0x1234);
    wr64(s1 + 16, 0);

    uint8_t* s2 = symtab + 2 * LD_SYM_SIZE;
    wr32(s2 + 0, 5);
    s2[4] = 0x20;
    s2[5] = 0;
    wr16(s2 + 6, 0);
    wr64(s2 + 8, 0);
    wr64(s2 + 16, 0);

    uint8_t* s3 = symtab + 3 * LD_SYM_SIZE;
    wr32(s3 + 0, 14);
    s3[4] = 0x10;
    s3[5] = 0;
    wr16(s3 + 6, 1);
    wr64(s3 + 8, 0x5678);
    wr64(s3 + 16, 0);

    linux_ld_reset();
    int idx = linux_ld_add_dep("libtest.so", DEP_BASE, 0x100000);
    assert(idx >= 0);
    linux_ld_dep_t* dep = &linux_ld_get_ctx()->deps[idx];
    dep->loaded = 1;
    dep->symtab_vaddr = SYMTAB_VADDR;
    dep->strtab_vaddr = STRTAB_VADDR;
    dep->strtab_size = 256;
    dep->syment = LD_SYM_SIZE;
    dep->gnu_hash_vaddr = 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestLinuxLdResolveSymbol(unittest.TestCase):

    def test_resolve_defined_symbol(self):
        run_c(STUBS + r'''
int main(void){
    setup_object();
    int defined = -1;
    uint64_t val = linux_ld_resolve_symbol("foo", &defined);
    assert(defined == 1);
    assert(val == DEP_BASE + 0x1234);
    return 0;
}
''', [], stub_gfx=True)

    def test_resolve_weak_undefined_symbol(self):
        run_c(STUBS + r'''
int main(void){
    setup_object();
    int defined = -1;
    uint64_t val = linux_ld_resolve_symbol("weak_sym", &defined);
    assert(defined == 0);
    assert(val == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_resolve_versioned_symbol_strips_at(self):
        run_c(STUBS + r'''
int main(void){
    setup_object();
    int defined = -1;
    uint64_t val = linux_ld_resolve_symbol("foo@GLIBC_2.2", &defined);
    assert(defined == 1);
    assert(val == DEP_BASE + 0x1234);
    return 0;
}
''', [], stub_gfx=True)

    def test_resolve_nonexistent_returns_zero(self):
        run_c(STUBS + r'''
int main(void){
    setup_object();
    int defined = -1;
    uint64_t val = linux_ld_resolve_symbol("no_such_symbol", &defined);
    assert(defined == 0);
    assert(val == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_resolve_second_object(self):
        run_c(STUBS + r'''
int main(void){
    setup_object();
    int idx2 = linux_ld_add_dep("libtest2.so", 0x800000, 0x100000);
    assert(idx2 >= 0);
    linux_ld_dep_t* dep2 = &linux_ld_get_ctx()->deps[idx2];
    dep2->loaded = 1;
    dep2->symtab_vaddr = SYMTAB_VADDR;
    dep2->strtab_vaddr = STRTAB_VADDR;
    dep2->strtab_size = 256;
    dep2->syment = LD_SYM_SIZE;
    dep2->gnu_hash_vaddr = 0;
    int defined = -1;
    uint64_t val = linux_ld_resolve_symbol("bar", &defined);
    assert(defined == 1);
    assert(val == DEP_BASE + 0x5678);
    return 0;
}
''', [], stub_gfx=True)

    def test_relocate_object_all_five_types(self):
        run_c(STUBS + r'''
#define DYN_VADDR   0x30000u
#define RELA_VADDR  0x40000u
#define LOC_BASE    0x50000u

static void put_dyn(int idx, int64_t tag, uint64_t val) {
    uint8_t* p = g_mem + DYN_VADDR + (uint64_t)idx * 16;
    wr64(p, (uint64_t)tag);
    wr64(p + 8, val);
}
static void put_rela(int idx, uint64_t off, uint32_t type, uint32_t sym, int64_t addend) {
    uint8_t* p = g_mem + RELA_VADDR + (uint64_t)idx * 24;
    wr64(p, off);
    wr64(p + 8, ((uint64_t)sym << 32) | type);
    wr64(p + 16, (uint64_t)addend);
}
static uint64_t rd_loc64(uint64_t off) {
    uint64_t v = 0;
    ld_hook_mem_read(LOC_BASE + off, &v, 8);
    return v;
}
static uint32_t rd_loc32(uint64_t off) {
    uint32_t v = 0;
    ld_hook_mem_read(LOC_BASE + off, &v, 4);
    return v;
}

int main(void){
    setup_object();
    int idx = linux_ld_find_dep("libtest.so");
    assert(idx >= 0);
    linux_ld_dep_t* dep = &linux_ld_get_ctx()->deps[idx];
    dep->base = LOC_BASE;
    dep->dyn_vaddr = DYN_VADDR;

    put_dyn(0, 7,  RELA_VADDR);
    put_dyn(1, 8,  5 * 24);
    put_dyn(2, 9,  24);
    put_dyn(3, 6,  SYMTAB_VADDR);
    put_dyn(4, 5,  STRTAB_VADDR);
    put_dyn(5, 0,  0);

    put_rela(0, 0,  R_X86_64_RELATIVE,  0, 0x1000);
    put_rela(1, 8,  R_X86_64_64,        1, 0x100);
    put_rela(2, 16, R_X86_64_GLOB_DAT,  1, 0);
    put_rela(3, 24, R_X86_64_JUMP_SLOT, 3, 0);
    put_rela(4, 32, R_X86_64_32,        1, 0);

    int rc = linux_ld_relocate_object(dep);
    assert(rc == 0);
    assert(dep->relocated == 1);

    assert(rd_loc64(0)  == LOC_BASE + 0x1000);
    assert(rd_loc64(8)  == LOC_BASE + 0x1234 + 0x100);
    assert(rd_loc64(16) == LOC_BASE + 0x1234);
    assert(rd_loc64(24) == LOC_BASE + 0x5678);
    assert(rd_loc32(32) == (uint32_t)(LOC_BASE + 0x1234));
    return 0;
}
''', [], stub_gfx=True)

    def test_relocate_unresolved_symbol_returns_error(self):
        run_c(STUBS + r'''
#define DYN_VADDR   0x30000u
#define RELA_VADDR  0x40000u
#define LOC_VADDR   0x50000u

static void put_dyn(int idx, int64_t tag, uint64_t val) {
    uint8_t* p = g_mem + DYN_VADDR + (uint64_t)idx * 16;
    wr64(p, (uint64_t)tag);
    wr64(p + 8, val);
}
static void put_rela(int idx, uint64_t off, uint32_t type, uint32_t sym, int64_t addend) {
    uint8_t* p = g_mem + RELA_VADDR + (uint64_t)idx * 24;
    wr64(p, off);
    wr64(p + 8, ((uint64_t)sym << 32) | type);
    wr64(p + 16, (uint64_t)addend);
}

int main(void){
    setup_object();
    uint8_t* strtab = g_mem + STRTAB_VADDR;
    strcpy((char*)strtab + 100, "ghost");
    uint8_t* symtab = g_mem + SYMTAB_VADDR;
    uint8_t* s4 = symtab + 4 * LD_SYM_SIZE;
    wr32(s4 + 0, 100);
    s4[4] = 0x10;
    wr16(s4 + 6, 0);
    wr64(s4 + 8, 0);

    int idx = linux_ld_find_dep("libtest.so");
    assert(idx >= 0);
    linux_ld_dep_t* dep = &linux_ld_get_ctx()->deps[idx];
    dep->dyn_vaddr = DYN_VADDR;

    put_dyn(0, 7,  RELA_VADDR);
    put_dyn(1, 8,  1 * 24);
    put_dyn(2, 9,  24);
    put_dyn(3, 6,  SYMTAB_VADDR);
    put_dyn(4, 5,  STRTAB_VADDR);
    put_dyn(5, 0,  0);

    put_rela(0, 0, R_X86_64_64, 4, 0);

    int rc = linux_ld_relocate_object(dep);
    assert(rc < 0);
    assert(dep->relocated == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_relocate_idempotent(self):
        run_c(STUBS + r'''
#define DYN_VADDR   0x30000u
#define RELA_VADDR  0x40000u

static void put_dyn(int idx, int64_t tag, uint64_t val) {
    uint8_t* p = g_mem + DYN_VADDR + (uint64_t)idx * 16;
    wr64(p, (uint64_t)tag);
    wr64(p + 8, val);
}
static void put_rela(int idx, uint64_t off, uint32_t type, uint32_t sym, int64_t addend) {
    uint8_t* p = g_mem + RELA_VADDR + (uint64_t)idx * 24;
    wr64(p, off);
    wr64(p + 8, ((uint64_t)sym << 32) | type);
    wr64(p + 16, (uint64_t)addend);
}

int main(void){
    setup_object();
    int idx = linux_ld_find_dep("libtest.so");
    assert(idx >= 0);
    linux_ld_dep_t* dep = &linux_ld_get_ctx()->deps[idx];
    dep->dyn_vaddr = DYN_VADDR;
    dep->relocated = 1;

    put_dyn(0, 7,  RELA_VADDR);
    put_dyn(1, 8,  1 * 24);
    put_dyn(2, 9,  24);
    put_dyn(3, 6,  SYMTAB_VADDR);
    put_dyn(4, 5,  STRTAB_VADDR);
    put_dyn(5, 0,  0);
    put_rela(0, 0, R_X86_64_RELATIVE, 0, 0x1000);

    int rc = linux_ld_relocate_object(dep);
    assert(rc == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_dep_registry_dedup_by_soname(self):
        run_c(STUBS + r'''
int main(void){
    linux_ld_reset();
    int a = linux_ld_add_dep("libA.so", 0x400000, 0x1000);
    int b = linux_ld_add_dep("libA.so", 0x500000, 0x1000);   /* 重复 soname */
    assert(a >= 0);
    assert(b == -17);                                        /* EEXIST: 重复 soname 拒绝 */
    assert(linux_ld_find_dep("libA.so") == a);
    return 0;
}
''', [], stub_gfx=True)

    def test_dep_registry_missing_returns_negative(self):
        run_c(STUBS + r'''
int main(void){
    linux_ld_reset();
    assert(linux_ld_find_dep("none") == -1);
    assert(linux_ld_find_dep("libGhost.so") == -1);
    return 0;
}
''', [], stub_gfx=True)

    def test_dep_table_limit_rejects_overflow(self):
        run_c(STUBS + r'''
int main(void){
    linux_ld_reset();
    int count = 0;
    char name[32];
    for (int i = 0; i < LINUX_LD_MAX_DEPS + 1; i++) {
        name[0]='l'; name[1]='i'; name[2]='b';
        int n = 3;
        if (i >= 10) { name[n++] = (char)('0' + i / 10); name[n++] = (char)('0' + i % 10); }
        else name[n++] = (char)('0' + i);
        name[n++]='.'; name[n++]='s'; name[n++]='o'; name[n]=0;
        int idx = linux_ld_add_dep(name, 0x400000u + (uint32_t)i * 0x1000u, 0x1000);
        if (idx >= 0) count++;
        else assert(idx == -28);
    }
    assert(count == LINUX_LD_MAX_DEPS);
    return 0;
}
''', [], stub_gfx=True)



if __name__ == "__main__":
    unittest.main()
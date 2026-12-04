"""Exercise real page-table/heap code without privileged CPU instructions.

PMM leaf addresses are bookkeeping-only in these cases; no host low-RAM mapping
is required, so remapping and permission regressions run on Windows and Linux.
"""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

from test_memory_lifecycle import CPU, IO

ROOT = pathlib.Path(__file__).resolve().parents[2]

SOURCE = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
int puts(const char* text);
static void test_fail(const char* expr) { puts(expr); exit(1); }
#undef assert
#define assert(expr) ((expr) ? (void)0 : test_fail(#expr))
static unsigned char arena[4*1024*1024] __attribute__((aligned(4096)));
#define KHEAP_START ((uintptr_t)arena)
#define KHEAP_LIMIT ((uintptr_t)(arena+sizeof(arena)))
#include "kheap.c"
static unsigned freed;
uint64_t pmm_alloc_frame(void) { return 0; }
void pmm_retain_frame(uint64_t pa) { (void)pa; }
void pmm_free_frame(uint64_t pa) {
    assert(pa == 0x60000000 || pa == 0x60001000);
    freed++;
}
#include "paging.c"
#include "uaccess.c"
#define TEST_NX (1ULL << 63)

static uint64_t setup(void) {
    kheap_set_limit(KHEAP_LIMIT);
    kheap_init();
    uint64_t root=(uintptr_t)alloc_table();
    assert(root);
    paging_switch(root);
    return root;
}
static void finish(uint64_t root) {
    paging_switch(0);
    paging_destroy(root);
    assert(kheap_used()==0 && mock_if==0x200);
}
static uint64_t* parent_entry(uint64_t va, int level) {
    const int shifts[]={39,30,21,12};
    uint64_t* table=(uint64_t*)(uintptr_t)mock_cr3;
    for(int i=0;i<level;i++)
        table=(uint64_t*)(uintptr_t)(table[(va>>shifts[i])&511]&PAGE_ADDR_MASK);
    return &table[(va>>shifts[level])&511];
}
static void permission_checks(int large) {
    uint64_t root=setup(), va=USER_CODE_BASE, flags=0;
    int leaf=large ? 2 : 3;
    if(large) assert(!paging_map_2m(va&~0x1FFFFFULL,0x60000000,PG_USER|PG_RW));
    else assert(!paging_map_4k(va,0x60000000,PG_USER|PG_RW));
    int64_t pa=paging_query(va+17,&flags);
    assert(pa>=0 && (flags&(PG_USER|PG_RW))==(PG_USER|PG_RW));
    for(int level=0;level<=leaf;level++) {
        uint64_t* entry=parent_entry(va,level), saved=*entry;
        *entry=saved&~PG_USER;
        assert(paging_query(va+17,&flags)==pa && !(flags&PG_USER));
        assert(!uaccess_ok((void*)(uintptr_t)va,1));
        assert(*entry==(saved&~PG_USER));
        *entry=saved&~PG_RW;
        assert(paging_query(va+17,&flags)==pa && !(flags&PG_RW));
        *entry=saved|TEST_NX;
        assert(paging_query(va+17,&flags)==pa && (flags&TEST_NX));
        *entry=saved;
    }
    finish(root);
}
static void one_gigabyte_permissions(void) {
    uint64_t root=setup(), va=0x40001000, flags;
    uint64_t* pdpt=alloc_table(); assert(pdpt);
    ((uint64_t*)(uintptr_t)root)[0]=(uintptr_t)pdpt|PG_PRESENT|PG_RW;
    pdpt[1]=0x80000000ULL|PG_PRESENT|PG_RW|PG_USER|PG_PS|TEST_NX;
    assert(paging_query(va,&flags)==0x80001000ULL);
    assert(!(flags&PG_USER) && (flags&TEST_NX));
    finish(root);
}
static void unmap_permissions(void) {
    uint64_t root=setup(), va=USER_CODE_BASE;
    assert(!paging_map_4k(va,0x60000000,PG_USER|PG_RW));
    assert(!paging_map_4k(va+4096,0x60001000,PG_USER|PG_RW));
    uint64_t* parent=parent_entry(va,1);
    *parent&=~(PG_USER|PG_RW);
    uint64_t saved=*parent;
    assert(!paging_unmap_4k(va));
    assert(*parent==saved);
    uint64_t flags;
    assert(paging_query(va+4096,&flags)==0x60001000);
    assert(!(flags&(PG_USER|PG_RW)));
    finish(root);
}
static void replace_small_pages(void) {
    uint64_t root=setup(), va=0x40000000;
    assert(!paging_map_2m(va,0x40000000,PG_USER|PG_RW));
    size_t baseline=kheap_used();
    for(unsigned round=0;round<64;round++) {
        assert(!paging_map_4k(va,0x60000000,PG_USER|PG_RW|PG_OWNED));
        assert(!paging_map_4k(va+4096,0x60001000,PG_USER|PG_RW|PG_OWNED));
        assert(kheap_used()>baseline);
        assert(!paging_map_2m(va,0x40000000,PG_USER|PG_RW));
        assert(freed==2*(round+1));
        assert(kheap_used()==baseline);
        uint64_t flags;
        assert(paging_query(va+8192,&flags)==(int64_t)(va+8192) && (flags&PG_PS));
        assert(!paging_map_2m(va,0x40000000,PG_USER|PG_RW));
        assert(freed==2*(round+1) && kheap_used()==baseline);
    }
    finish(root);
    assert(freed==128);
}
static void replace_stats(void) {
    uint64_t root=setup(), va=0x40000000;
    assert(!paging_map_2m(va,0x40000000,PG_USER|PG_RW));
    size_t baseline=kheap_used();
    paging_release_reset_stats();
    uint64_t prev_tables=0;
    for(unsigned round=0;round<64;round++) {
        assert(!paging_map_4k(va,0x60000000,PG_USER|PG_RW|PG_OWNED));
        assert(!paging_map_4k(va+4096,0x60001000,PG_USER|PG_RW|PG_OWNED));
        assert(!paging_map_2m(va,0x40000000,PG_USER|PG_RW));
        assert(kheap_used()==baseline);
        uint64_t owned=0,tables=0;
        paging_release_stats(&owned,&tables);
        assert(owned==2*(round+1));
        assert(tables>=prev_tables);
        prev_tables=tables;
    }
    uint64_t owned=0,tables=0;
    paging_release_stats(&owned,&tables);
    assert(owned==128);
    assert(tables==64);
    finish(root);
}
int main(int argc,char** argv) {
    assert(argc==2);
    if(!strcmp(argv[1],"permissions4k")) permission_checks(0);
    else if(!strcmp(argv[1],"permissions2m")) permission_checks(1);
    else if(!strcmp(argv[1],"permissions1g")) one_gigabyte_permissions();
    else if(!strcmp(argv[1],"unmap")) unmap_permissions();
    else if(!strcmp(argv[1],"replace")) replace_small_pages();
    else if(!strcmp(argv[1],"replace-stats")) replace_stats();
    else assert(0);
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
class PagingLifecycleTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        path = pathlib.Path(cls.temp.name)
        for name, value in (("cpu.h", CPU), ("io.h", IO), ("test.c", SOURCE)):
            (path / name).write_text(value, encoding="utf-8")
        cls.executable = path / "test.exe"
        result = subprocess.run(
            [shutil.which("gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
             "-I", str(path), "-I", str(ROOT / "kernel/core"),
             "-I", str(ROOT / "kernel/drivers"), str(path / "test.c"),
             "-o", str(cls.executable)], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stderr)

    def run_case(self, name):
        result = subprocess.run([str(self.executable), name],
                                capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_4k_effective_permissions(self):
        self.run_case("permissions4k")

    def test_2m_effective_permissions(self):
        self.run_case("permissions2m")

    def test_1g_effective_permissions(self):
        self.run_case("permissions1g")

    def test_unmap_preserves_parent_permissions(self):
        self.run_case("unmap")

    def test_large_remap_releases_owned_pages_and_table(self):
        self.run_case("replace")

    def test_release_stats_after_64_replacements(self):
        self.run_case("replace-stats")


if __name__ == "__main__":
    unittest.main()

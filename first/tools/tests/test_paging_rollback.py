"""Fault-inject real page-table operations and verify ownership rollback."""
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
#include <stdlib.h>
#include <string.h>
int puts(const char*);
static void fail(const char* expression) { puts(expression); exit(1); }
#undef assert
#define assert(expression) ((expression) ? (void)0 : fail(#expression))
static unsigned char arena[4*1024*1024] __attribute__((aligned(4096)));
#define KHEAP_START ((uintptr_t)arena)
#define KHEAP_LIMIT ((uintptr_t)(arena+sizeof(arena)))
#define kmalloc heap_malloc
#include "kheap.c"
#undef kmalloc
static int table_budget=-1, table_attempts;
void* kmalloc(size_t size) {
    table_attempts++;
    if (!table_budget) return 0;
    if (table_budget>0) table_budget--;
    return heap_malloc(size);
}
static unsigned char frames[16][4096] __attribute__((aligned(4096)));
static unsigned refs[16];
static int frame_budget=-1;
static int frame_index(uint64_t pa) {
    assert(pa >= (uintptr_t)frames && pa < (uintptr_t)(frames+16));
    assert(!(pa&4095));
    return (int)((pa-(uintptr_t)frames)/4096);
}
uint64_t pmm_alloc_frame(void) {
    if (!frame_budget) return 0;
    if (frame_budget>0) frame_budget--;
    for (int i=0;i<16;i++) if (!refs[i]) {
        refs[i]=1; memset(frames[i],0,4096); return (uintptr_t)frames[i];
    }
    return 0;
}
void pmm_retain_frame(uint64_t pa) { int i=frame_index(pa); assert(refs[i]); refs[i]++; }
void pmm_free_frame(uint64_t pa) { int i=frame_index(pa); assert(refs[i]); refs[i]--; }
#include "paging.c"

static uint64_t setup(void) {
    kheap_set_limit(KHEAP_LIMIT); kheap_init();
    uint64_t root=(uintptr_t)alloc_table(); assert(root); paging_switch(root);
    return root;
}
static void finish(uint64_t root) {
    paging_switch(0); paging_destroy(root);
    assert(kheap_used()==0 && paging_table_bytes()==0 && mock_if==0x200);
    for (int i=0;i<16;i++) assert(!refs[i]);
}
static void empty_tree_failures(int large) {
    uint64_t root=setup(), original[512];
    memcpy(original,(void*)(uintptr_t)root,sizeof(original));
    uint64_t heap=kheap_used(), tables=paging_table_bytes();
    for (int budget=0;budget<(large?2:3);budget++) {
        for (int repeat=0;repeat<8;repeat++) {
            table_budget=budget;
            int rc=large ? paging_map_2m(0x40000000,0x60000000,PG_USER|PG_RW) :
                          paging_map_4k(0x40000000,0x60000000,PG_USER|PG_RW);
            assert(rc==-1 && mock_if==0x200);
            assert(!memcmp(original,(void*)(uintptr_t)root,sizeof(original)));
            assert(paging_query(0x40000000,0)==-1);
            assert(kheap_used()==heap && paging_table_bytes()==tables);
        }
    }
    table_budget=-1;
    assert(!paging_map_4k(0x40000000,0x60000000,PG_USER|PG_RW));
    finish(root);
}
static void ancestor_permissions(void) {
    uint64_t root=setup();
    assert(!paging_map_4k(0x40000000,0x60000000,PG_USER|PG_RW));
    uint64_t* pml4=(uint64_t*)(uintptr_t)root;
    pml4[0]&=~(PG_USER|PG_RW);
    uint64_t* pdpt=(uint64_t*)(uintptr_t)(pml4[0]&PAGE_ADDR_MASK);
    uint64_t saved_root=pml4[0], saved_pdpt[512];
    memcpy(saved_pdpt,pdpt,sizeof(saved_pdpt));
    uint64_t heap=kheap_used(), tables=paging_table_bytes();
    table_budget=1;
    assert(paging_map_4k(0x80000000,0x60001000,PG_USER|PG_RW)==-1);
    assert(pml4[0]==saved_root && !memcmp(pdpt,saved_pdpt,sizeof(saved_pdpt)));
    uint64_t flags=0;
    assert(paging_query(0x40000000,&flags)==0x60000000 && !(flags&(PG_USER|PG_RW)));
    assert(kheap_used()==heap && paging_table_bytes()==tables);
    finish(root);
}
static void large_split_failure(int attributes) {
    uint64_t root=setup();
    uint64_t* pml4=(uint64_t*)(uintptr_t)root;
    uint64_t* pdpt=alloc_table(); assert(pdpt);
    pml4[0]=(uintptr_t)pdpt|PG_PRESENT;
    pdpt[1]=0x80000000ULL|PG_PRESENT|PG_RW|PG_USER|PG_PS|PG_NX|0x1000;
    uint64_t saved_root=pml4[0], saved_large=pdpt[1];
    uint64_t heap=kheap_used(), tables=paging_table_bytes(), flags;
    assert(paging_query(0x40003000,&flags)==0x80003000);
    uint64_t old_flags=flags;
    table_budget=1;  // Split 1GB into 2MB, then fail allocating the 4KB PT.
    int rc=attributes ? paging_set_4k_flags(0x40003000,PG_PRESENT|PG_USER|PG_RW) :
                        paging_map_4k(0x40003000,0x60000000,PG_USER|PG_RW);
    assert(rc==-1 && mock_if==0x200);
    assert(pml4[0]==saved_root && pdpt[1]==saved_large);
    assert(paging_query(0x40003000,&flags)==0x80003000 && flags==old_flags);
    assert(kheap_used()==heap && paging_table_bytes()==tables);
    finish(root);
}
static void missing_attributes(void) {
    uint64_t root=setup(), heap=kheap_used(), tables=paging_table_bytes();
    int attempts=table_attempts;
    assert(paging_set_4k_flags(0x40000000,PG_PRESENT|PG_RW)==-1);
    assert(table_attempts==attempts && kheap_used()==heap && paging_table_bytes()==tables);
    assert(!paging_map_4k(0x40000000,0,PG_USER|PG_RW));
    assert(!paging_set_4k_flags(0x40000000,PG_PRESENT|PG_USER|PG_NX));
    uint64_t flags;
    assert(paging_query(0x40000000,&flags)==0 && !(flags&PG_RW) && (flags&PG_NX));
    heap=kheap_used(); attempts=table_attempts;
    assert(paging_set_4k_flags(0x40001000,PG_PRESENT|PG_RW)==-1);
    assert(table_attempts==attempts && kheap_used()==heap);
    finish(root);
}
static void assert_parent(uint64_t root, uint64_t heap, uint64_t tables) {
    assert(mock_cr3==root && mock_if==0x200);
    assert(kheap_used()==heap && paging_table_bytes()==tables);
    for (int i=0;i<16;i++) assert(refs[i]==(unsigned)(i<3));
    for (int i=0;i<4096;i++) {
        assert(frames[0][i]==0x19 && frames[1][i]==0x5A && frames[2][i]==0xA5);
    }
}
static void clone_failures(void) {
    uint64_t root=setup();
    uint64_t shared=pmm_alloc_frame(), a=pmm_alloc_frame(), b=pmm_alloc_frame();
    memset((void*)(uintptr_t)shared,0x19,4096);
    memset((void*)(uintptr_t)a,0x5A,4096);
    memset((void*)(uintptr_t)b,0xA5,4096);
    assert(!paging_map_4k(0x100000,shared,PG_RW|PG_OWNED));
    assert(!paging_map_4k(USER_CODE_BASE,a,PG_USER|PG_RW|PG_OWNED));
    assert(!paging_map_4k(USER_CODE_BASE+4096,b,PG_USER|PG_RW|PG_OWNED));
    uint64_t heap=kheap_used(), tables=paging_table_bytes();
    for (int budget=0;budget<(int)(tables/4096);budget++) {
        table_budget=budget;
        assert(!paging_clone_full());
        assert_parent(root,heap,tables);
    }
    table_budget=-1;
    for (int budget=0;budget<2;budget++) {
        frame_budget=budget;
        assert(!paging_clone_full());
        assert_parent(root,heap,tables);
    }
    frame_budget=-1;
    uint64_t child=paging_clone_full(); assert(child);
    assert(refs[0]==2);
    paging_switch(child);
    uint64_t child_a=(uint64_t)paging_query(USER_CODE_BASE,0);
    assert(child_a!=a && !memcmp((void*)(uintptr_t)a,(void*)(uintptr_t)child_a,4096));
    ((unsigned char*)(uintptr_t)child_a)[0]=0xFF;
    assert(frames[1][0]==0x5A);
    paging_switch(root); paging_destroy(child);
    assert_parent(root,heap,tables);
    finish(root);
}
int main(int argc,char** argv) {
    assert(argc==2);
    if (!strcmp(argv[1],"empty4k")) empty_tree_failures(0);
    else if (!strcmp(argv[1],"empty2m")) empty_tree_failures(1);
    else if (!strcmp(argv[1],"permissions")) ancestor_permissions();
    else if (!strcmp(argv[1],"split")) large_split_failure(0);
    else if (!strcmp(argv[1],"split-flags")) large_split_failure(1);
    else if (!strcmp(argv[1],"missing-flags")) missing_attributes();
    else if (!strcmp(argv[1],"clone")) clone_failures();
    else assert(0);
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
class PagingRollbackTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="fsos-paging-rollback-")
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

    def test_failed_4k_maps_release_every_new_ancestor(self):
        self.run_case("empty4k")

    def test_failed_2m_maps_release_every_new_ancestor(self):
        self.run_case("empty2m")

    def test_failed_map_restores_restricted_ancestor_permissions(self):
        self.run_case("permissions")

    def test_failed_split_restores_original_large_page_and_pat(self):
        self.run_case("split")

    def test_failed_attribute_split_restores_original_large_page(self):
        self.run_case("split-flags")

    def test_missing_attributes_do_not_allocate_and_physical_zero_is_valid(self):
        self.run_case("missing-flags")

    def test_clone_failure_releases_copies_without_damaging_parent(self):
        self.run_case("clone")


if __name__ == "__main__":
    unittest.main()

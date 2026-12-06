"""Real page-table protection, ownership and W^X with host-backed PMM frames."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

from test_memory_lifecycle import CPU, IO

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = r'''
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int puts(const char*);
static void check(int ok, const char* expr) { if (!ok) { puts(expr); exit(1); } }
#define CHECK(expr) check(!!(expr), #expr)
static unsigned char arena[4*1024*1024] __attribute__((aligned(4096)));
#define KHEAP_START ((uintptr_t)arena)
#define KHEAP_LIMIT ((uintptr_t)(arena+sizeof(arena)))
#include "kheap.c"
static unsigned char frames[8][4096] __attribute__((aligned(4096)));
static unsigned refs[8], releases;
static int budget = -1;
static unsigned index_of(uint64_t pa) {
    CHECK(pa >= (uintptr_t)frames && pa < (uintptr_t)(frames+8) && !(pa&4095));
    return (unsigned)((pa-(uintptr_t)frames)/4096);
}
uint64_t pmm_alloc_frame(void) {
    if (!budget) return 0;
    if (budget > 0) budget--;
    for (unsigned i=0; i<8; i++) if (!refs[i]) {
        refs[i]=1; memset(frames[i],0,4096); return (uintptr_t)frames[i];
    }
    return 0;
}
void pmm_retain_frame(uint64_t pa) { unsigned i=index_of(pa); CHECK(refs[i]); refs[i]++; }
void pmm_free_frame(uint64_t pa) { unsigned i=index_of(pa); CHECK(refs[i]); refs[i]--; releases++; }
#include "paging.c"
#include "uaccess.c"
#define FSOS_WX_HOST_TEST 1
#include "sec_wx.c"
#define DATA_FLAGS (PG_PRESENT|PG_USER|PG_RW|PG_NX)

static uint64_t setup(void) {
    kheap_set_limit(KHEAP_LIMIT); kheap_init();
    uint64_t root=(uintptr_t)alloc_table(); CHECK(root); paging_switch(root);
    CHECK(wx_init(1)==0); paging_set_wx_policy(wx_check);
    return root;
}
static void finish(uint64_t root) {
    paging_switch(0); paging_destroy(root);
    CHECK(kheap_used()==0 && paging_table_bytes()==0 && mock_if==0x200);
    for (unsigned i=0; i<8; i++) CHECK(refs[i]==0);
}
static uint64_t add_page(uint64_t va, int user) {
    uint64_t pa=pmm_alloc_frame(); CHECK(pa);
    memset((void*)(uintptr_t)pa,0xA5,4096);
    CHECK(!paging_map_4k(va,pa,PG_PRESENT|PG_RW|PG_NX|PG_OWNED|(user?PG_USER:0)));
    return pa;
}
static void restore_none(void) {
    uint64_t root=setup(), va=USER_CODE_BASE, pa=add_page(va,1), flags;
    uint64_t heap=kheap_used(), tables=paging_table_bytes();
    for (unsigned i=0; i<3; i++) {
        CHECK(!paging_set_4k_flags(va,PG_USER));
        CHECK(!paging_set_4k_flags(va,PG_USER));
        CHECK(paging_query(va,0)==-1);
        CHECK(!uaccess_ok((void*)(uintptr_t)va,1));
        CHECK(!uaccess_write_ok((void*)(uintptr_t)va,1));
        CHECK(paging_user_bytes(root)==4096);
        CHECK(!paging_set_4k_flags(va,PG_PRESENT|PG_USER|PG_NX));
        CHECK(paging_query(va,&flags)==(int64_t)pa && !(flags&PG_RW) && (flags&PG_NX));
        CHECK(uaccess_ok((void*)(uintptr_t)va,1) && !uaccess_write_ok((void*)(uintptr_t)va,1));
        CHECK(((unsigned char*)(uintptr_t)pa)[0]==0xA5 && refs[index_of(pa)]==1);
        CHECK(kheap_used()==heap && paging_table_bytes()==tables);
    }
    finish(root); CHECK(releases==1);
}
static void zero_frame(void) {
    uint64_t root=setup(), va=USER_CODE_BASE;
    CHECK(!paging_map_4k(va,0,DATA_FLAGS));
    CHECK(!paging_set_4k_flags(va,0));
    CHECK(paging_query(va,0)==-1);
    CHECK(!paging_set_4k_flags(va,PG_PRESENT|PG_USER|PG_NX));
    CHECK(paging_query(va,0)==0);
    CHECK(paging_set_4k_flags(va+4096,DATA_FLAGS)==-1);
    finish(root); CHECK(releases==0);
}
static void dispose_none(int mode) {
    uint64_t root=setup(), va=0x40000000, pa=add_page(va,1);
    CHECK(!paging_set_4k_flags(va,PG_USER));
    if (mode==1) {
        CHECK(!paging_unmap_4k(va)); CHECK(!paging_unmap_4k(va));
        CHECK(paging_set_4k_flags(va,DATA_FLAGS)==-1);
    } else if (mode==2) {
        uint64_t replacement=add_page(va,1);
        CHECK(pa!=replacement && refs[index_of(pa)]==0 && refs[index_of(replacement)]==1);
    } else if (mode==3) {
        CHECK(!paging_map_2m(va,0x60000000,DATA_FLAGS));
    }
    if (mode) CHECK(refs[index_of(pa)]==0);
    finish(root); CHECK(releases==(unsigned)(mode==2?2:1));
}
static void clone_none(int fail) {
    uint64_t root=setup(), va=USER_CODE_BASE;
    uint64_t shared=add_page(0x100000,0), a=add_page(va,1), b=add_page(va+4096,1);
    CHECK(!paging_set_4k_flags(0x100000,0));
    /* A zero-flags protection request must retain private user ownership. */
    CHECK(!paging_set_4k_flags(va,0));
    CHECK(!paging_set_4k_flags(va+4096,PG_USER));
    uint64_t heap=kheap_used(), tables=paging_table_bytes();
    if (fail) {
        for (budget=0; budget<2;) {
            int next=budget+1;
            CHECK(!paging_clone_full());
            CHECK(mock_cr3==root && kheap_used()==heap && paging_table_bytes()==tables);
            CHECK(refs[index_of(shared)]==1 && refs[index_of(a)]==1 && refs[index_of(b)]==1);
            CHECK(paging_query(va,0)==-1 && paging_query(va+4096,0)==-1);
            budget=next;
        }
        budget=-1;
    } else {
        uint64_t child=paging_clone_full(); CHECK(child);
        CHECK(refs[index_of(shared)]==2 && paging_user_bytes(child)==8192);
        paging_switch(child);
        CHECK(paging_query(va,0)==-1 && paging_query(0x100000,0)==-1);
        CHECK(!paging_set_4k_flags(va,DATA_FLAGS));
        uint64_t copy=(uint64_t)paging_query(va,0);
        CHECK(copy!=a && !memcmp((void*)(uintptr_t)a,(void*)(uintptr_t)copy,4096));
        ((unsigned char*)(uintptr_t)copy)[0]=0x19;
        CHECK(((unsigned char*)(uintptr_t)a)[0]==0xA5);
        paging_switch(root); paging_destroy(child);
        CHECK(kheap_used()==heap && paging_table_bytes()==tables && refs[index_of(shared)]==1);
        CHECK(paging_query(va,0)==-1);
    }
    finish(root);
}
static void wx_rejected(int large) {
    uint64_t root=setup(), va=0x40000000, flags;
    if (large) CHECK(!paging_map_2m(va,0x60000000,DATA_FLAGS));
    else add_page(va,1);
    int64_t pa=paging_query(va,&flags);
    uint64_t heap=kheap_used(), tables=paging_table_bytes(), old_flags=flags;
    uint64_t* ancestor=(uint64_t*)(uintptr_t)root;
    ancestor[0]&=~PG_RW;
    uint64_t old_ancestor=ancestor[0];
    for (unsigned i=0; i<2; i++) {
        mock_if=i?0:0x200;
        CHECK(paging_set_4k_flags(va,PG_PRESENT|PG_USER|PG_RW)==-13);
        CHECK(mock_if==(i?0:0x200) && ancestor[0]==old_ancestor);
        CHECK(paging_query(va,&flags)==pa && flags==(old_flags&~PG_RW));
        CHECK(kheap_used()==heap && paging_table_bytes()==tables && releases==0);
    }
    mock_if=0x200;
    CHECK(!paging_set_4k_flags(va,PG_PRESENT|PG_USER));
    CHECK(paging_query(va,&flags)==pa && !(flags&(PG_RW|PG_NX)));
    CHECK(!paging_set_4k_flags(va,DATA_FLAGS));
    CHECK(paging_query(va,&flags)==pa && (flags&(PG_RW|PG_NX))==(PG_RW|PG_NX));
    finish(root);
}
int main(int argc,char** argv) {
    CHECK(argc==2);
    if (!strcmp(argv[1],"restore")) restore_none();
    else if (!strcmp(argv[1],"zero")) zero_frame();
    else if (!strcmp(argv[1],"destroy")) dispose_none(0);
    else if (!strcmp(argv[1],"unmap")) dispose_none(1);
    else if (!strcmp(argv[1],"replace4k")) dispose_none(2);
    else if (!strcmp(argv[1],"replace2m")) dispose_none(3);
    else if (!strcmp(argv[1],"clone")) clone_none(0);
    else if (!strcmp(argv[1],"clone-fail")) clone_none(1);
    else if (!strcmp(argv[1],"wx4k")) wx_rejected(0);
    else if (!strcmp(argv[1],"wx2m")) wx_rejected(1);
    else return 2;
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
class PagingProtectionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="fsos-protection-")
        cls.addClassCleanup(cls.temp.cleanup)
        path = pathlib.Path(cls.temp.name)
        for name, source in (("cpu.h", CPU), ("io.h", IO), ("test.c", SOURCE)):
            (path / name).write_text(source, encoding="utf-8")
        cls.binary = path / "test.exe"
        result = subprocess.run([
            shutil.which("gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
            "-I", str(path), "-I", str(ROOT / "kernel/core"),
            "-I", str(ROOT / "kernel/drivers"), str(path / "test.c"), "-o", str(cls.binary),
        ], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stderr)

    def run_case(self, name):
        result = subprocess.run([str(self.binary), name], capture_output=True, text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_none_restores_same_frame_content_and_resident_accounting(self):
        self.run_case("restore")

    def test_zero_physical_frame_is_distinct_from_an_unmapped_page(self):
        self.run_case("zero")

    def test_destroy_releases_inaccessible_owned_frame(self):
        self.run_case("destroy")

    def test_unmap_releases_inaccessible_owned_frame_once(self):
        self.run_case("unmap")

    def test_4k_replacement_releases_inaccessible_owned_frame(self):
        self.run_case("replace4k")

    def test_2m_replacement_releases_inaccessible_owned_frame(self):
        self.run_case("replace2m")

    def test_clone_keeps_inaccessible_private_pages_isolated(self):
        self.run_case("clone")

    def test_clone_failure_rolls_back_inaccessible_frames(self):
        self.run_case("clone-fail")

    def test_wx_rejection_preserves_4k_mapping_and_interrupts(self):
        self.run_case("wx4k")

    def test_wx_rejection_does_not_split_large_page(self):
        self.run_case("wx2m")

#!/usr/bin/env python3
"""test_mprotect.py - FR-L-06: paging_set_4k_flags 的权限跟踪契约。"""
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
uint64_t pmm_alloc_frame(void) { return 0; }
void pmm_retain_frame(uint64_t pa) { (void)pa; }
void pmm_free_frame(uint64_t pa) { (void)pa; }
#include "paging.c"
#include "uaccess.c"

static uint64_t setup(void) {
    kheap_set_limit(KHEAP_LIMIT);
    kheap_init();
    uint64_t root = (uintptr_t)alloc_table();
    assert(root);
    paging_switch(root);
    return root;
}
static void finish(uint64_t root) {
    paging_switch(0);
    paging_destroy(root);
    assert(kheap_used() == 0);
}

static void flags_tracking(void) {
    uint64_t root = setup(), va = USER_CODE_BASE, flags = 0;
    assert(!paging_map_4k(va, 0x60000000, PG_USER | PG_RW | PG_NX));
    assert(!paging_set_4k_flags(va, PG_PRESENT | PG_USER | PG_NX));
    assert(paging_query(va, &flags) == 0x60000000);
    assert((flags & PG_USER) && !(flags & PG_RW) && (flags & PG_NX));

    assert(!paging_set_4k_flags(va, PG_PRESENT | PG_USER | PG_RW));
    assert(paging_query(va, &flags) == 0x60000000);
    assert((flags & (PG_USER | PG_RW)) == (PG_USER | PG_RW) && !(flags & PG_NX));

    assert(!paging_set_4k_flags(va, PG_USER));       /* PROT_NONE */
    assert(paging_query(va, &flags) == -1);          /* 无 PRESENT */
    assert(!paging_set_4k_flags(va, PG_PRESENT | PG_USER | PG_NX));
    assert(paging_query(va, &flags) == 0x60000000);
    finish(root);
}

static void split_2m_on_protect(void) {
    uint64_t root = setup();
    uint64_t va = USER_CODE_BASE & ~0x1FFFFFULL, flags = 0;
    assert(!paging_map_2m(va, 0x40000000, PG_USER | PG_RW));
    assert(!paging_set_4k_flags(va + 0x1000, PG_PRESENT | PG_USER | PG_NX));
    assert(paging_query(va + 0x1000, &flags) == 0x40001000);
    assert(!(flags & PG_PS) && (flags & PG_NX));
    assert(paging_query(va, &flags) >= 0 && !(flags & PG_PS));
    finish(root);
}

static void unmapped_rejected(void) {
    uint64_t root = setup();
    assert(paging_set_4k_flags(USER_CODE_BASE + 0x200000, PG_PRESENT | PG_USER) == -1);
    finish(root);
}

int main(int argc, char** argv) {
    assert(argc == 2);
    if (!strcmp(argv[1], "flags")) flags_tracking();
    else if (!strcmp(argv[1], "split")) split_2m_on_protect();
    else if (!strcmp(argv[1], "unmapped")) unmapped_rejected();
    else assert(0);
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
class MprotectTests(unittest.TestCase):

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

    def test_permission_tracking(self):
        self.run_case("flags")

    def test_2m_split(self):
        self.run_case("split")

    def test_unmapped_rejected(self):
        self.run_case("unmapped")

    def test_linux_mprotect_wiring(self):
        source = (ROOT / "kernel/core/linux.c").read_text(encoding="utf-8")
        self.assertIn("FR-L-06", source)
        self.assertIn("paging_set_4k_flags", source)


if __name__ == "__main__":
    unittest.main()
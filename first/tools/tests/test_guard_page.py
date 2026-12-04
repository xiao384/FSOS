#!/usr/bin/env python3
"""test_guard_page.py - K1-T3 守卫页安装/命中/释放契约（宿主桩）。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include "kernel/core/mm_guard.c"

static int g_maps;
static int g_releases;
static uint64_t g_last_flags;
int paging_map_4k(uint64_t vaddr, uint64_t paddr, uint64_t flags) {
    (void)vaddr; (void)paddr; (void)flags; g_maps++; return 0;
}
int paging_set_4k_flags(uint64_t vaddr, uint64_t flags) {
    (void)vaddr; g_last_flags = flags; g_releases++; return 0;
}
'''


class GuardPageTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_install_and_hit(self):
        self.check(r'''
uint64_t gva = 0;
assert(mm_guard_install(0x2000, 16384, &gva) == 0);
assert(gva == 0x1000);
assert(mm_guard_count() == 1);
assert(mm_guard_hit(0x1000) == 1);
assert(mm_guard_hit(0x1FFF) == 1);
assert(mm_guard_hit(0x2000) == 0);
''')

    def test_reject_misaligned_and_small(self):
        self.check(r'''
uint64_t gva = 0;
assert(mm_guard_install(0x1800, 16384, &gva) == -1);
assert(mm_guard_install(0x2000, 2048, &gva) == -1);
assert(mm_guard_count() == 0);
''')

    def test_table_full(self):
        self.check(r'''
uint64_t gva = 0;
for (int i = 0; i < MM_GUARD_MAX; i++)
    assert(mm_guard_install((uint64_t)(0x10000 + i * 0x2000), 16384, &gva) == 0);
assert(mm_guard_count() == MM_GUARD_MAX);
assert(mm_guard_install(0x80000, 16384, &gva) == -1);
''')

    def test_release_restores_writable(self):
        self.check(r'''
uint64_t gva = 0;
assert(mm_guard_install(0x4000, 16384, &gva) == 0);
assert(gva == 0x3000);
mm_guard_release(gva);
assert(mm_guard_hit(0x3000) == 0);
assert(mm_guard_count() == 0);
assert(g_releases == 1);
assert((g_last_flags & 2) != 0);   /* PG_RW */
''')

    def test_sched_and_idt_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        sched = (root / "kernel/core/sched.c").read_text(encoding="utf-8")
        idt = (root / "kernel/drivers/idt.c").read_text(encoding="utf-8")
        self.assertIn("mm_guard_install", sched)
        self.assertIn("mm_guard_release", sched)
        self.assertIn("mm_guard_hit", idt)


if __name__ == "__main__":
    unittest.main()
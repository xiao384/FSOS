#!/usr/bin/env python3
"""test_kheap_leak.py - K1-T1 堆标签、10^5 次生命周期与泄漏归因。"""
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

static void check_conservation(kheap_report_t* report) {
    size_t sum = 0;
    for (int t = 0; t < KTAG_COUNT; t++) sum += report->live_bytes[t];
    assert(sum == kheap_used());
}

int main(void) {
    kheap_set_limit(KHEAP_LIMIT);
    kheap_init();
    kheap_report_t report;
    assert(kheap_used() == 0);

    void* a = kmalloc_tag(100, KTAG_GUI);
    void* b = kmalloc_tag(200, KTAG_VFS);
    assert(a && b);
    assert(get_tag(a) == KTAG_GUI);
    assert(get_tag(b) == KTAG_VFS);
    kheap_report(&report);
    assert(report.live_bytes[KTAG_GUI] >= 132);
    assert(report.live_bytes[KTAG_VFS] >= 232);
    check_conservation(&report);
    kfree(a); kfree(b);
    kheap_report(&report);
    assert(report.live_bytes[KTAG_GUI] == 0);
    assert(report.live_bytes[KTAG_VFS] == 0);
    check_conservation(&report);

    void* out_of_range = kmalloc_tag(10, 250);
    assert(out_of_range && get_tag(out_of_range) == KTAG_OTHER);
    kfree(out_of_range);

    void* untagged = kmalloc(64);
    assert(untagged && get_tag(untagged) == KTAG_NONE);
    untagged = krealloc(untagged, 8192);
    assert(untagged && get_tag(untagged) == KTAG_NONE);
    kfree(untagged);
    kfree(NULL);

    void* tagged = kmalloc_tag(64, KTAG_NET);
    void* moved = krealloc(tagged, 8192);
    assert(moved && get_tag(moved) == KTAG_NET);
    kfree(moved);
    kheap_report(&report);
    assert(report.live_bytes[KTAG_NET] == 0);
    check_conservation(&report);

    static void* slots[1024];
    unsigned seed = 12345u;
    for (int i = 0; i < 100000; i++) {
        seed = seed * 1103515245u + 12345u;
        int idx = (int)((seed >> 8) % 1024u);
        if (slots[idx]) {
            kfree(slots[idx]);
            slots[idx] = 0;
        } else {
            size_t size = ((seed >> 16) % 512) + 1;
            uint8_t tag = (uint8_t)((seed >> 24) % KTAG_COUNT);
            slots[idx] = kmalloc_tag(size, tag);
            assert(slots[idx] != 0);
        }
    }
    for (int i = 0; i < 1024; i++) {
        if (slots[i]) { kfree(slots[i]); slots[i] = 0; }
    }
    kheap_report(&report);
    check_conservation(&report);
    assert(kheap_used() == 0);
    assert(report.largest_free > 0);
    assert(report.frag_permille <= 1000);

    size_t bytes = 0;
    void* leak = kmalloc_tag(128 * 1024, KTAG_SANDBOX);
    assert(leak);
    assert(kheap_leak_tag(64 * 1024, &bytes) == KTAG_SANDBOX);
    assert(bytes >= 128 * 1024);
    kfree(leak);
    assert(kheap_leak_tag(64 * 1024, &bytes) == -1);

    puts("PASS");
    return 0;
}
'''


class KheapLeakTests(unittest.TestCase):

    @unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
    def test_tag_lifecycle_and_conservation(self):
        with tempfile.TemporaryDirectory() as td:
            path = pathlib.Path(td)
            for name, source in (("cpu.h", CPU), ("io.h", IO), ("test.c", SOURCE)):
                (path / name).write_text(source, encoding="utf-8")
            command = [shutil.which("gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
                       "-I", str(path), "-I", str(ROOT / "kernel/core"),
                       "-I", str(ROOT / "kernel/drivers"),
                       str(path / "test.c"), "-o", str(path / "test.exe")]
            built = subprocess.run(command, capture_output=True, text=True,
                                   encoding="utf-8", errors="replace")
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(path / "test.exe")], capture_output=True,
                                 text=True, encoding="utf-8", errors="replace",
                                 timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("PASS", run.stdout)


if __name__ == "__main__":
    unittest.main()
"""Exercise real PMM reference bookkeeping without dereferencing physical RAM."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

from test_memory_lifecycle import CPU

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = r'''
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
int puts(const char *text);
static void require(int ok, const char *expr) { if (!ok) { puts(expr); exit(1); } }
#define CHECK(expr) require(!!(expr), #expr)
char __kernel_end;
#include "pmm.c"
void kheap_set_limit(uint64_t limit) { (void)limit; }
size_t kheap_used(void) { return 0; }
uint64_t paging_table_bytes(void) { return 0; }
uint64_t mm_reclaim(uint64_t budget) { (void)budget; return 0; }
int mm_oom_handle(uint64_t free_frames) { (void)free_frames; return 0; }

static uint64_t setup(void) {
    pmm_init();
    /* The host's __kernel_end is not a guest physical address. Expose four
     * synthetic free frames after init; the real allocator reserves them,
     * but skip pmm_alloc_frame's physical zero-fill on the host. */
    const uint32_t first = 0x200000 / PMM_PAGE;
    for (uint32_t i = first; i < first + 4; i++) {
        g_frame_ref[i] = 0;
        g_frame_bitmap[i >> 3] &= (uint8_t)~(1u << (i & 7));
    }
    pmm_set_phys_total(0x204000);
    s_search_hint = first;
    uint64_t flags = irq_save();
    uint64_t pa = pmm_try_alloc_locked();
    irq_restore(flags);
    CHECK(pa == 0x200000 && pmm_allocated_bytes() == PMM_PAGE);
    CHECK(pmm_free_frames() == 3);
    return pa;
}

static void invalid_addresses(int retain) {
    uint64_t pa = setup();
    const uint64_t invalid[] = {
        0, pa + 1, 0x100000000ULL, 0x100000000ULL + pa,
        (1ULL << 44) + pa, (1ULL << 63) + pa,
        UINT64_MAX & ~(PMM_PAGE - 1)
    };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        if (retain) pmm_retain_frame(invalid[i]);
        else pmm_free_frame(invalid[i]);
        CHECK(pmm_allocated_bytes() == PMM_PAGE);
        CHECK(pmm_free_frames() == 3);
    }
    /* Invalid retains must not keep an otherwise unreferenced page alive. */
    pmm_free_frame(pa);
    CHECK(pmm_allocated_bytes() == 0 && pmm_free_frames() == 4);
    CHECK(pmm_try_alloc_locked() == pa);
}

static void reference_lifetime(unsigned refs) {
    uint64_t pa = setup();
    for (unsigned i = 1; i < refs; i++) pmm_retain_frame(pa);
    /* Reaching the largest exact count must not itself pin the page. */
    if (refs > 1) {
        for (unsigned i = 0; i < 10; i++) {
            pmm_free_frame(pa);
            pmm_retain_frame(pa);
        }
    }
    for (unsigned i = 1; i < refs; i++) {
        pmm_free_frame(pa);
        CHECK(pmm_allocated_bytes() == PMM_PAGE && pmm_free_frames() == 3);
    }
    pmm_free_frame(pa);
    CHECK(pmm_allocated_bytes() == 0 && pmm_free_frames() == 4);
    /* Stale releases/retains do not resurrect or underflow a free page. */
    pmm_free_frame(pa);
    pmm_retain_frame(pa);
    CHECK(pmm_allocated_bytes() == 0 && pmm_free_frames() == 4);
    CHECK(pmm_try_alloc_locked() == pa);
}

static void overflow_is_pinned(unsigned refs) {
    uint64_t pa = setup();
    for (unsigned i = 1; i < refs; i++) pmm_retain_frame(pa);
    /* Overflow loses the exact count: even excess releases must never make
     * this frame available to another owner. Accounting stays charged. */
    for (unsigned i = 0; i < 600; i++) {
        pmm_free_frame(pa);
        CHECK(pmm_allocated_bytes() == PMM_PAGE && pmm_free_frames() == 3);
    }
    pmm_retain_frame(pa);
    CHECK(pmm_try_alloc_locked() != pa);
}

static void reserved_frames(void) {
    setup();
    const uint64_t reserved[] = {0x80000, 0x100000, 0x1000000,
        KHEAP_START, 0x1C000000, 0x20000000, 0xC0000000, 0xFFFFF000};
    for (unsigned i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++) {
        for (unsigned r = 0; r < 300; r++) {
            pmm_retain_frame(reserved[i]);
            pmm_free_frame(reserved[i]);
        }
        CHECK(g_frame_ref[reserved[i] / PMM_PAGE] == PMM_REF_RESERVED);
    }
    CHECK(pmm_allocated_bytes() == PMM_PAGE && pmm_free_frames() == 3);
}

static void lowered_ceiling(void) {
    uint64_t pa = setup();
    pmm_retain_frame(pa);
    pmm_set_phys_total(pa);
    pmm_free_frame(pa);
    CHECK(pmm_allocated_bytes() == PMM_PAGE);
    pmm_free_frame(pa);
    CHECK(pmm_allocated_bytes() == 0);
    pmm_set_phys_total(0x204000);
    CHECK(pmm_free_frames() == 4 && pmm_try_alloc_locked() == pa);
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    if (!strcmp(argv[1], "invalid-free")) invalid_addresses(0);
    else if (!strcmp(argv[1], "invalid-retain")) invalid_addresses(1);
    else if (!strcmp(argv[1], "normal")) reference_lifetime(2);
    else if (!strcmp(argv[1], "maximum")) reference_lifetime(254);
    else if (!strcmp(argv[1], "overflow")) overflow_is_pinned(300);
    else if (!strcmp(argv[1], "overflow-boundary")) overflow_is_pinned(255);
    else if (!strcmp(argv[1], "reserved")) reserved_frames();
    else if (!strcmp(argv[1], "lowered-ceiling")) lowered_ceiling();
    else if (!strcmp(argv[1], "interrupts-disabled")) {
        mock_if = 0;
        reference_lifetime(4);
        CHECK(mock_if == 0);
        return 0;
    } else return 2;
    CHECK(mock_if == 0x200);
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC is required")
class TestPMMReferences(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="fsos-pmm-")
        cls.addClassCleanup(cls.temp.cleanup)
        path = pathlib.Path(cls.temp.name)
        (path / "cpu.h").write_text(CPU, encoding="utf-8")
        (path / "test.c").write_text(SOURCE, encoding="utf-8")
        cls.binary = path / "test.exe"
        result = subprocess.run([
            shutil.which("gcc"), "-std=c11", "-O2", "-Wall", "-Wextra",
            "-I", str(path), "-I", str(ROOT / "kernel/core"),
            str(path / "test.c"), "-o", str(cls.binary),
        ], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)

    def run_case(self, name):
        result = subprocess.run([str(self.binary), name], capture_output=True,
                                text=True, encoding="utf-8", errors="replace", timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_invalid_free_cannot_alias_a_live_frame(self):
        self.run_case("invalid-free")

    def test_invalid_retain_cannot_alias_a_live_frame(self):
        self.run_case("invalid-retain")

    def test_shared_frame_lives_until_last_reference(self):
        self.run_case("normal")

    def test_maximum_exact_count_can_still_be_released(self):
        self.run_case("maximum")

    def test_overflow_never_recycles_a_still_shared_frame(self):
        self.run_case("overflow")

    def test_first_overflow_pins_the_frame(self):
        self.run_case("overflow-boundary")

    def test_reserved_frames_cannot_be_released(self):
        self.run_case("reserved")

    def test_lowered_memory_ceiling_still_allows_releasing_live_frames(self):
        self.run_case("lowered-ceiling")

    def test_operations_preserve_disabled_interrupts(self):
        self.run_case("interrupts-disabled")

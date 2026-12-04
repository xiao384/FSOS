#!/usr/bin/env python3
"""test_selftest.py - K0-T3 内核自检骨架契约（宿主 include + 桩）。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]

HARNESS = r'''
#define SELFTEST_HOST_TEST 1
#include <assert.h>
#include <string.h>
#include "kernel/core/diag_selftest.c"

static char g_out[2048];
static int g_out_len;
void selftest_host_emit(const char* text) {
    while (text && *text && g_out_len < (int)sizeof(g_out) - 1)
        g_out[g_out_len++] = *text++;
    g_out[g_out_len] = 0;
}
static size_t g_used = 1024, g_free = 65536;
static uint64_t g_cr3 = 0x1000;
static int g_drv = 3;
static int g_vfs_ok = 16;
static uint32_t g_ticks = 5;
static uint32_t g_tick_step = 1;
static unsigned g_tick_reads;
static unsigned g_stalled_reads;
static int g_irq_enabled = 1;
size_t kheap_used(void) { return g_used; }
size_t kheap_free_total(void) { return g_free; }
int kheap_leak_tag(size_t threshold, size_t* bytes) { (void)threshold; (void)bytes; return -1; }
uint64_t paging_get_cr3(void) { return g_cr3; }
int selftest_host_irq_enabled(void) { return g_irq_enabled; }
uint32_t get_ticks(void) {
    uint32_t value = g_ticks;
    if (g_tick_reads++ >= g_stalled_reads) g_ticks += g_tick_step;
    return value;
}
int drv_count(void) { return g_drv; }
int vfs_getdents(const char* cwd, const char* path, void* buf, size_t len) {
    (void)cwd; (void)path; (void)buf; (void)len;
    return g_vfs_ok;
}
'''


class SelftestTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_boot_selftests_follow_safe_sti_and_gate_the_sentinel(self):
        source = (ROOT / 'kernel/core/kernel.c').read_text(encoding='utf-8')
        enable = source.index('__asm__ volatile("sti")')
        test = source.index('selftest_failed = (selftest_run() != 0)')
        sentinel = source.index('if (!selftest_failed) serial_puts("FSOS_BOOT_OK')
        for prerequisite in ('sched_init();', 'sysgui_init();', 'int nr = net_init();',
                             'launch_ring3("userland",'):
            self.assertLess(source.index(prerequisite), enable)
        self.assertLess(enable, test)
        self.assertLess(test, sentinel)

    def test_prints_seven_rows_in_order(self):
        self.check(r'''
g_out_len = 0;
assert(selftest_run() == 0);
static const char* expected[] = {
    "[selftest] name=memtopo status=ok reason=ok",
    "[selftest] name=paging status=ok reason=ok",
    "[selftest] name=irq status=ok reason=ok",
    "[selftest] name=timer status=ok reason=ok",
    "[selftest] name=kheap status=ok reason=ok",
    "[selftest] name=drivers status=ok reason=ok",
    "[selftest] name=fsmount status=ok reason=ok"
};
const char* cursor = g_out;
for (int i = 0; i < 7; i++) {
    const char* hit = strstr(cursor, expected[i]);
    assert(hit != 0);
    cursor = hit + strlen(expected[i]);
}
assert(selftest_run() == 0);
assert(sizeof(selftest_record_t) == 32);
assert(selftest_get(SELFTEST_MEMTOPO)->required == 1);
assert(selftest_get(SELFTEST_FSMOUNT)->required == 0);
''')

    def test_required_fail_returns_eio_and_blocks(self):
        self.check(r'''
g_out_len = 0; g_cr3 = 0;
assert(selftest_run() == -5);
assert(selftest_blocked() == 1);
assert(strstr(g_out, "[selftest] name=paging status=fail reason=notready") != 0);
''')

    def test_optional_fail_degrades_and_continues(self):
        self.check(r'''
g_out_len = 0; g_vfs_ok = -1;
assert(selftest_run() == 0);
assert(selftest_blocked() == 0);
assert(strstr(g_out, "[selftest] name=fsmount status=fail reason=notready") != 0);
assert(strstr(g_out, "[degrade] non-required selftest failed") != 0);
''')

    def test_disabled_interrupts_are_explicitly_skipped_without_enabling_them(self):
        self.check(r'''
g_out_len = 0; g_ticks = 0; g_tick_step = 0; g_irq_enabled = 0;
assert(selftest_run() == 0);
assert(g_irq_enabled == 0);
assert(strstr(g_out, "[selftest] name=timer status=skip reason=noperm") != 0);
''')

    def test_timer_waits_for_actual_first_irq_from_zero(self):
        self.check(r'''
g_ticks = 0; g_stalled_reads = 32;
selftest_reason_t reason = SELFTEST_REASON_NOTREADY;
assert(probe_timer(&reason) == SELFTEST_OK);
assert(reason == SELFTEST_REASON_OK);
assert(g_tick_reads > g_stalled_reads);
''')

    def test_stopped_zero_and_nonzero_clocks_block_boot_with_bounded_reads(self):
        self.check(r'''
for (int nonzero = 0; nonzero < 2; nonzero++) {
    g_ticks = nonzero ? 42 : 0;
    g_tick_step = 0; g_tick_reads = 0;
    assert(selftest_run() == -5);
    assert(selftest_blocked() == 1);
    assert(selftest_get(SELFTEST_TIMER)->status == SELFTEST_FAIL);
    assert(selftest_get(SELFTEST_TIMER)->reason == SELFTEST_REASON_TIMEOUT);
    assert(g_tick_reads >= SELFTEST_TIMER_POLL_LIMIT);
    assert(g_tick_reads < SELFTEST_TIMER_POLL_LIMIT + 32);
}
''')

    def test_timer_accepts_unsigned_tick_rollover(self):
        self.check(r'''
g_ticks = UINT32_MAX;
selftest_reason_t reason = SELFTEST_REASON_NOTREADY;
assert(probe_timer(&reason) == SELFTEST_OK);
assert(reason == SELFTEST_REASON_OK);
''')

    def test_timer_rejects_backwards_tick_counter(self):
        self.check(r'''
g_ticks = 42; g_tick_step = UINT32_MAX;
selftest_reason_t reason = SELFTEST_REASON_OK;
assert(probe_timer(&reason) == SELFTEST_FAIL);
assert(reason == SELFTEST_REASON_MISMATCH);
''')

    def test_export_contains_all_rows(self):
        self.check(r'''
g_out_len = 0;
assert(selftest_run() == 0);
char buf[512];
size_t n = selftest_export(buf, sizeof buf);
assert(n > 0);
assert(strstr(buf, "name=memtopo") != 0);
assert(strstr(buf, "name=fsmount") != 0);
''')


if __name__ == "__main__":
    unittest.main()

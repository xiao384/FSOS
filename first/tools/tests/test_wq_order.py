#!/usr/bin/env python3
"""test_wq_order.py - K2-T6 延迟队列 FIFO、满队、丢弃与 p95 契约。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#define IRQ_WQ_HOST_TEST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/irq_wq.c"

static uint32_t g_now = 1;
uint32_t get_ticks(void) { return g_now; }

static int g_order[8];
static int g_n;
static void cb(void* arg) { g_order[g_n++] = (int)(uintptr_t)arg; }
'''


class WqOrderTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_fifo_and_budget(self):
        self.check(r'''
g_n = 0;
assert(wq_post(cb, (void*)1) == 0);
assert(wq_post(cb, (void*)2) == 0);
assert(wq_post(cb, (void*)3) == 0);
assert(wq_pending() == 3);
assert(wq_drain_budget(2) == 2);
assert(g_n == 2 && g_order[0] == 1 && g_order[1] == 2);
assert(wq_pending() == 1);
assert(wq_drain_budget(4) == 1 && g_order[2] == 3);
assert(wq_pending() == 0);
''')

    def test_full_queue_and_drop(self):
        self.check(r'''
g_n = 0;
for (int i = 0; i < 64; i++) assert(wq_post(cb, (void*)i) == 0);
assert(wq_post(cb, (void*)99) == -28);
assert(wq_drop_count() == 1);
assert(wq_pending() == 64);
assert(wq_drain_budget(64) == 64);
assert(wq_pending() == 0);
''')

    def test_null_and_zero_budget(self):
        self.check(r'''
assert(wq_post(0, 0) == -22);
assert(wq_drain_budget(0) == 0);
assert(wq_drain_budget(-1) == 0);
''')

    def test_p95_needs_samples_then_reports(self):
        self.check(r'''
g_n = 0; g_now = 1;
assert(wq_latency_p95_us() == 0);
for (int i = 0; i < 200; i++) {
    assert(wq_post(cb, (void*)i) == 0);
    g_now += 1;
    assert(wq_drain_budget(1) == 1);
}
uint64_t p95 = wq_latency_p95_us();
assert(p95 > 0);
''')

    def test_tick_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/core/sched.c").read_text(encoding="utf-8")
        self.assertIn("wq_drain_budget(4)", text)


if __name__ == "__main__":
    unittest.main()
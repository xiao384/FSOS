#!/usr/bin/env python3
"""test_trace_export.py - K1-T4 跟踪环、字段序与缓冲不足语义。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/diag_trace.c"

static uint32_t g_ticks = 1;
uint32_t get_ticks(void) { return g_ticks++; }
'''


class TraceExportTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_disabled_by_default(self):
        self.check(r'''
trace_reset();
assert(trace_enabled() == 0);
trace_emit(TRACE_SCHED, 1, 2, 3);
char buf[256];
size_t n = trace_export(buf, sizeof buf);
assert(n == 0);
assert(buf[0] == 0);
''')

    def test_field_order_and_count(self):
        self.check(r'''
trace_reset();
trace_enable(1);
trace_emit(TRACE_SYSCALL, 7, 11, 22);
trace_emit(TRACE_SCHED, 9, 33, 44);
char buf[512];
size_t n = trace_export(buf, sizeof buf);
assert(n > 0);
assert(strstr(buf, "7 2 11 22") != 0);
assert(strstr(buf, "9 1 33 44") != 0);
''')

    def test_short_buffer_returns_needed(self):
        self.check(r'''
trace_reset();
trace_enable(1);
trace_emit(TRACE_IRQ, 1, 2, 3);
char small[4];
size_t need = trace_export(small, sizeof small);
assert(need > sizeof small);
char big[256];
size_t got = trace_export(big, sizeof big);
assert(got + 1 == need);
''')

    def test_overflow_counts_and_overwrites(self):
        self.check(r'''
trace_reset();
trace_enable(1);
for (int i = 0; i < TRACE_RING + 5; i++) trace_emit(TRACE_IRQ, i, 0, 0);
assert(trace_overflow_count() == 5);
char big[TRACE_RING * 40];
size_t n = trace_export(big, sizeof big);
assert(n > 0);
assert(strstr(big, "1028 ") != 0);   /* 最后一条仍在 */
assert(strstr(big, " 0 3 0 0\n") == 0);  /* pid=0 最旧 5 条已被覆盖 */
''')

    def test_zero_hook_macro_shape(self):
        source = __import__("pathlib").Path(__file__).resolve().parents[2] / "kernel/core/diag_trace.h"
        text = source.read_text(encoding="utf-8")
        self.assertIn("#define trace_point(type, pid, arg1, arg2) ((void)0)", text)


if __name__ == "__main__":
    unittest.main()
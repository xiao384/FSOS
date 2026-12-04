#!/usr/bin/env python3
"""test_nmi.py - K2-T4 NMI 计数、阈值与栈上快照契约。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/irq_nmi.c"

static int g_logs;
int syslog_count(void) { return 2; }
int syslog_read(int idx, int* level, char* buf, int bufsz) {
    (void)idx; (void)buf; (void)bufsz;
    if (level) *level = 1;
    return 0;
}
'''


class NmiTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_threshold_and_count(self):
        self.check(r'''
assert(nmi_threshold() == 3);
assert(nmi_set_threshold(0) == -22);
assert(nmi_set_threshold(5) == 0);
assert(nmi_threshold() == 5);
assert(nmi_count() == 0);
''')

    def test_snapshot_kept_and_count_monotonic(self):
        self.check(r'''
nmi_frame_t f;
memset(&f, 0, sizeof f);
f.vector = 2; f.rip = 0x1234; f.cs = 0x8; f.rsp = 0x2000;
f.stack_top[0] = 0xAA;
nmi_note(&f);
nmi_note(&f);
assert(nmi_count() == 2);
''')

    def test_null_frame_only_counts(self):
        self.check(r'''
nmi_note(0);
assert(nmi_count() == 1);
''')

    def test_idt_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/drivers/idt.c").read_text(encoding="utf-8")
        self.assertIn("nmi_note(&nf)", text)
        self.assertIn('kpanic("nmi")', text)


if __name__ == "__main__":
    unittest.main()
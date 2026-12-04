#!/usr/bin/env python3
"""test_kptr.py - K3-T3 kptr_restrict 级别、掩码与降级契约。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/sec_kptr.c"

static int g_pid = 7;
int sched_current_pid(void) { return g_pid; }
'''


class KptrTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_default_restrict_and_mask(self):
        self.check(r'''
assert(kptr_restrict() == 1);
g_pid = 7;
assert(kptr_privileged() == 0);
assert(kptr_mask(0x1234) == 0);
g_pid = 0;
assert(kptr_privileged() == 1);
assert(kptr_mask(0x1234) == 0x1234);
''')

    def test_level_zero_disables_mask(self):
        self.check(r'''
g_pid = 7;
assert(kptr_set_restrict(0) == 0);
assert(kptr_mask(0x1234) == 0x1234);
''')

    def test_level_two_masks_non_privileged(self):
        self.check(r'''
g_pid = 7;
assert(kptr_set_restrict(2) == 0);
assert(kptr_mask(0x1234) == 0);
g_pid = 0;
assert(kptr_mask(0x1234) == 0x1234);
''')

    def test_bad_level_falls_back_to_one(self):
        self.check(r'''
assert(kptr_set_restrict(9) == -22);
assert(kptr_restrict() == 1);
assert(kptr_set_restrict(-1) == -22);
assert(kptr_restrict() == 1);
''')

    def test_status_and_procfs_wiring(self):
        self.check(r'''
char buf[64];
assert(kptr_status(buf, sizeof buf) > 0);
assert(strstr(buf, "kptr_restrict=") != 0);
''')
        source = (ROOT / "kernel/core/procfs.c").read_text(encoding="utf-8")
        self.assertIn('"kallsyms"', source)
        self.assertIn("kptr_mask", source)


if __name__ == "__main__":
    unittest.main()
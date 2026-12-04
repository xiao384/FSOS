#!/usr/bin/env python3
"""test_recover_policy.py - K4-T3 ring0 软恢复判定与 3 次升级边界。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include "kernel/core/recover_policy.c"
'''


class RecoverPolicyTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_user_page_fault_is_recoverable(self):
        self.check(r'''
assert(recover_classify(14, USER_SPACE_START + 0x1000, 0x1A00000)
       == RECOVER_KILL_TASK);
''')

    def test_kernel_fault_is_panic(self):
        self.check(r'''
assert(recover_classify(14, 0x100000, 0x1A00000) == RECOVER_PANIC);
''')

    def test_double_fault_always_panic(self):
        self.check(r'''
assert(recover_classify(8, USER_SPACE_START, 0x1A00000) == RECOVER_PANIC);
''')

    def test_bad_stack_pointer_panics(self):
        self.check(r'''
assert(recover_classify(14, USER_SPACE_START, 0x100) == RECOVER_PANIC);
''')

    def test_strike_counter(self):
        self.check(r'''
assert(recover_count(14) == 0);
recover_note(14); recover_note(14); recover_note(14);
assert(recover_count(14) == 3);
assert(recover_count(8) == 0);
''')

    def test_idt_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/drivers/idt.c").read_text(encoding="utf-8")
        self.assertIn("recover_classify", text)
        self.assertIn("RECOVER_MAX_STRIKES", text)


if __name__ == "__main__":
    unittest.main()
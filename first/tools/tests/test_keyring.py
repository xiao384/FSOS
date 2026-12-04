#!/usr/bin/env python3
"""test_keyring.py - K3-T4 密钥槽主体隔离、销毁清零与错误码。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/sec_keyring.c"

static int g_pid = 7;
int sched_current_pid(void) { return g_pid; }
'''


class KeyringTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_put_read_same_owner(self):
        self.check(r'''
uint8_t secret[32];
for (int i = 0; i < 32; i++) secret[i] = (uint8_t)(0xA0 + i);
g_pid = 7;
assert(key_put(0, secret, 32) == 0);
uint8_t out[32];
memset(out, 0, sizeof out);
assert(key_read(0, out, sizeof out) == 32);
assert(memcmp(out, secret, 32) == 0);
assert(key_destroy(0) == 0);
''')

    def test_other_subject_denied(self):
        self.check(r'''
uint8_t secret[8] = {1,2,3,4,5,6,7,8};
g_pid = 7;
assert(key_put(1, secret, 8) == 0);
g_pid = 8;
uint8_t out[8];
assert(key_read(1, out, sizeof out) == -1);
assert(key_destroy(1) == -1);
''')

    def test_destroy_zeroes_and_enoent(self):
        self.check(r'''
uint8_t secret[4] = {9,8,7,6};
g_pid = 7;
assert(key_put(2, secret, 4) == 0);
assert(key_destroy(2) == 0);
uint8_t out[4];
assert(key_read(2, out, sizeof out) == -2);
assert(key_destroy(2) == -2);
''')

    def test_error_codes(self):
        self.check(r'''
uint8_t secret[33] = {0};
g_pid = 7;
assert(key_put(8, secret, 1) == -22);
assert(key_put(0, secret, 0) == -22);
assert(key_put(0, secret, 33) == -7);
uint8_t out[4];
assert(key_read(8, out, sizeof out) == -22);
''')

    def test_no_export_of_secret(self):
        source = (ROOT / "kernel/core/sec_keyring.c").read_text(encoding="utf-8")
        self.assertNotIn("syslog", source)
        self.assertNotIn("serial_debug", source)
        self.assertNotIn("printf", source)
        procfs = (ROOT / "kernel/core/procfs.c").read_text(encoding="utf-8")
        self.assertNotIn("key_read", procfs)


if __name__ == "__main__":
    unittest.main()
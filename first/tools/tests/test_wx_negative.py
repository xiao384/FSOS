#!/usr/bin/env python3
"""test_wx_negative.py - K3-T2 W^X 策略负例（宿主）。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_WX_HOST_TEST 1
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "kernel/core/sec_wx.c"
'''


class WxNegativeTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_enabled_rejects_rw_without_nx(self):
        self.check(r'''
assert(wx_init(1) == 0);
assert(wx_enabled() == 1);
assert(wx_check(0x20020000, PG_USER | PG_RW | PG_NX) == 0);
assert(wx_check(0x20020000, PG_USER | PG_RW) == -13);
assert(wx_check(0x20020000, PG_USER | PG_NX) == 0);
''')

    def test_kernel_pages_not_policed(self):
        self.check(r'''
assert(wx_init(1) == 0);
assert(wx_check(0x100000, PG_RW) == 0);
assert(wx_check(0x1800000, PG_RW) == 0);
''')

    def test_disabled_allows_all(self):
        self.check(r'''
assert(wx_init(0) == 0);
assert(wx_enabled() == 0);
assert(wx_check(0x20020000, PG_USER | PG_RW) == 0);
''')

    def test_status_reports_nxe_and_wp(self):
        self.check(r'''
assert(wx_init(1) == 0);
char buf[80];
assert(wx_status(buf, sizeof buf) > 0);
assert(strstr(buf, "wx=on") != 0);
assert(strstr(buf, "nxe=") != 0);
assert(strstr(buf, "wp=") != 0);
''')

    def test_paging_injection_is_reverse_dependency_free(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        source = (root / "kernel/core/paging.c").read_text(encoding="utf-8")
        self.assertIn("paging_set_wx_policy", source)
        self.assertNotIn('#include "sec_wx.h"', source)


if __name__ == "__main__":
    unittest.main()
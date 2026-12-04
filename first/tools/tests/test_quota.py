#!/usr/bin/env python3
"""test_quota.py - K4-T5 软/硬阈值与配置回落。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include "kernel/core/vfs_quota.c"

static int g_soft_cfg = 80;
static int g_hard_cfg = 95;
static int g_warns;
int config_get_int(const char* key, int def) {
    (void)def;
    if (strcmp(key, "fs_quota_soft_pct") == 0) return g_soft_cfg;
    if (strcmp(key, "fs_quota_hard_pct") == 0) return g_hard_cfg;
    return 0;
}
void syslog(int level, const char* fmt, ...) {
    (void)fmt;
    if (level == SYSLOG_WARN) g_warns++;
}
'''


class QuotaTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_default_and_set(self):
        self.check(r'''
vfs_quota_init();
assert(vfs_quota_soft_pct() == 80);
assert(vfs_quota_hard_pct() == 95);
assert(vfs_quota_set(70, 90) == 0);
assert(vfs_quota_soft_pct() == 70 && vfs_quota_hard_pct() == 90);
assert(vfs_quota_set(90, 80) == -22);
assert(vfs_quota_set(0, 50) == -22);
''')

    def test_soft_warn_then_hard_enospc(self):
        self.check(r'''
vfs_quota_init();
assert(vfs_quota_check(50, 100) == 0);
assert(vfs_quota_check(85, 100) == 0);
assert(g_warns == 1);
assert(vfs_quota_check(96, 100) == -28);
''')

    def test_bad_config_falls_back(self):
        self.check(r'''
g_soft_cfg = 0; g_hard_cfg = 0;
vfs_quota_init();
assert(vfs_quota_soft_pct() == 80);
assert(vfs_quota_hard_pct() == 95);
''')

    def test_zero_total_rejected(self):
        self.check(r'''
vfs_quota_init();
assert(vfs_quota_check(0, 0) == -22);
''')
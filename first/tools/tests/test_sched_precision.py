#!/usr/bin/env python3
"""test_sched_precision.py - K1-T5 饥饿事件与睡眠漂移导出契约。"""
import pathlib
import unittest

from test_gui_framework import run_c
from test_procfs import PROC_STUBS

ROOT = pathlib.Path(__file__).resolve().parents[2]



class SchedPrecisionTests(unittest.TestCase):

    def test_sched_diag_export(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "procfs.h"
''' + PROC_STUBS + r'''
#include "procfs.c"
int main(void){
    g_sched_events = 2;
    g_sched_longest = 2100;
    g_sched_drift = 3;
    char buf[512];
    int n = procfs_generate("/proc/sched_diag", buf, sizeof buf);
    assert(n > 0);
    assert(strstr(buf, "events=2") != 0);
    assert(strstr(buf, "longest_wait_ms=2100") != 0);
    assert(strstr(buf, "sleep_drift_permille=3") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_sched_source_contracts(self):
        source = (ROOT / "kernel/core/sched.c").read_text(encoding="utf-8")
        self.assertIn("STARVE_WINDOW_MS 2000", source)
        self.assertIn("sched_starve_drain", source)
        self.assertIn("g_sleep_err_total", source)
        self.assertIn("sched_sleep_drift", source)
        self.assertIn("switch_in_count", source)
        self.assertIn("wait_since_tick", source)


if __name__ == "__main__":
    unittest.main()
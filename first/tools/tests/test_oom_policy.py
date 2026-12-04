#!/usr/bin/env python3
"""test_oom_policy.py - K1-T2 水位、回收与 OOM 处置契约（宿主桩）。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/mm_watermark.c"

static uint64_t g_free = 100;
static int g_has_candidate;
static int g_candidate_pid = 7;
static int g_terminate_ok = 1;
static int g_kills;
static int g_last_pid;
static int g_log_count;
static int g_cfg_value;

uint64_t pmm_free_frames(void) { return g_free; }
int sched_oom_select(int* pid, uint64_t* bytes) {
    if (!g_has_candidate) return 0;
    if (pid) *pid = g_candidate_pid;
    if (bytes) *bytes = 1 << 20;
    return 1;
}
int sched_terminate(int pid) {
    g_kills++;
    g_last_pid = pid;
    return g_terminate_ok;
}
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; g_log_count++; }
int config_get_int(const char* key, int def) { (void)key; (void)def; return g_cfg_value; }
'''


class OomPolicyTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_default_watermark_and_invalid_set(self):
        self.check(r'''
mm_watermark_init(1000);
assert(mm_watermark_frames() == 50);
assert(mm_watermark_set(1000) == -22);
assert(mm_watermark_set(100) == 0);
assert(mm_watermark_frames() == 100);
g_free = 99; assert(mm_should_reclaim() == 1);
g_free = 101; assert(mm_should_reclaim() == 0);
''')

    def test_reclaim_reports_zero_without_faking(self):
        self.check(r'''
mm_watermark_init(1000);
assert(mm_reclaim_count() == 0);
assert(mm_reclaim(64) == 0);
assert(mm_reclaim_count() == 1);
''')

    def test_oom_kills_largest_candidate(self):
        self.check(r'''
mm_watermark_init(1000);
g_has_candidate = 1; g_terminate_ok = 1;
assert(mm_oom_handle(10) == 1);
assert(g_kills == 1 && g_last_pid == 7);
assert(mm_oom_count() == 1);
''')

    def test_no_candidate_logs_once_and_counts(self):
        self.check(r'''
mm_watermark_init(1000);
g_log_count = 0; g_has_candidate = 0;
assert(mm_oom_handle(10) == 0);
assert(mm_oom_handle(10) == 0);
assert(mm_oom_handle(10) == 0);
assert(mm_oom_count() == 3);
assert(g_log_count == 1);
''')

    def test_same_pid_streak_blocks_third_kill(self):
        self.check(r'''
mm_watermark_init(1000);
g_has_candidate = 1; g_terminate_ok = 1; g_kills = 0;
assert(mm_oom_handle(1) == 1);
assert(mm_oom_handle(1) == 1);
assert(mm_oom_handle(1) == 0);
assert(g_kills == 2);
assert(mm_oom_count() == 3);
''')

    def test_terminate_failure_keeps_system_alive(self):
        self.check(r'''
mm_watermark_init(1000);
g_has_candidate = 1; g_terminate_ok = 0;
assert(mm_oom_handle(1) == 0);
assert(mm_oom_count() == 1);
''')

    def test_config_reload_valid_and_fallback(self):
        self.check(r'''
mm_watermark_init(1000);
g_cfg_value = 120;
mm_watermark_reload();
assert(mm_watermark_frames() == 120);
g_cfg_value = 0;
mm_watermark_reload();
assert(mm_watermark_frames() == 50);
g_log_count = 0;
g_cfg_value = 5000;
mm_watermark_reload();
assert(mm_watermark_frames() == 50);
assert(g_log_count == 1);
''')

    def test_pmm_oom_wiring_is_static(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        source = (root / "kernel/core/pmm.c").read_text(encoding="utf-8")
        self.assertIn("mm_reclaim(64)", source)
        self.assertIn("mm_oom_handle(pmm_free_frames())", source)


if __name__ == "__main__":
    unittest.main()
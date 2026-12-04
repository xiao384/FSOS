#!/usr/bin/env python3
"""test_init_stage.py - K0-T9 初始化阶段诊断契约。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]

HARNESS = r'''
#define INIT_STAGE_HOST_TEST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/init_stage.c"

static char g_out[2048];
static int g_len;
void init_stage_host_emit(const char* text) {
    while (text && *text && g_len < (int)sizeof(g_out) - 1) g_out[g_len++] = *text++;
    g_out[g_len] = 0;
}
static uint32_t g_ticks = 1;
uint32_t get_ticks(void) { return g_ticks++; }
'''


class InitStageTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_names_are_fixed_and_ordered(self):
        self.check(r'''
static const char* expected[] = {
    "heap", "gdt-syscall", "paging", "pmm",
    "drivers", "sched", "vfs", "config-syslog"
};
for (int i = 0; i < 8; i++) assert(!strcmp(init_stage_name((init_stage_t)i), expected[i]));
assert(init_stage_is_core(INIT_STAGE_HEAP) == 1);
assert(init_stage_is_core(INIT_STAGE_VFS) == 1);
assert(init_stage_is_core(INIT_STAGE_CONFIG_SYSLOG) == 0);
assert(!strcmp(init_stage_name((init_stage_t)99), "unknown"));
''')

    def test_begin_end_output(self):
        self.check(r'''
g_len = 0;
init_stage_begin(INIT_STAGE_HEAP);
init_stage_end(INIT_STAGE_HEAP);
assert(strstr(g_out, "[init] stage=heap begin") != 0);
assert(strstr(g_out, "[init] stage=heap status=ok elapsed_ms=") != 0);
''')

    def test_required_fail_panics_in_host(self):
        self.check(r'''
g_len = 0;
assert(init_stage_fail(INIT_STAGE_PAGING, -5, 1) == -1);
assert(init_stage_host_panic_count() == 1);
assert(strstr(g_out, "[init] stage=paging status=fail code=-5") != 0);
''')

    def test_optional_fail_degrades_once(self):
        self.check(r'''
g_len = 0;
assert(init_stage_fail(INIT_STAGE_VFS, -5, 0) == 0);
assert(init_stage_fail(INIT_STAGE_VFS, -5, 0) == 0);
assert(init_stage_host_degrade_count() == 1);
assert(strstr(g_out, "[degrade] feature=vfs reason=-5") != 0);
''')

    def test_unknown_stage_does_not_panic(self):
        self.check(r'''
g_len = 0;
assert(init_stage_fail((init_stage_t)99, -1, 0) == 0);
assert(init_stage_host_panic_count() == 0);
assert(strstr(g_out, "stage=unknown") != 0);
''')


if __name__ == "__main__":
    unittest.main()
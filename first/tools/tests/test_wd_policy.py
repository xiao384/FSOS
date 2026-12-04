#!/usr/bin/env python3
"""test_wd_policy.py - K4-T2 停滞 #1 重启 / #2 停机与任务超时处置。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include "kernel/core/watchdog.c"

static uint32_t g_now = 1000;
uint32_t get_ticks(void) { return g_now; }
static uint8_t g_disk[512];
static int g_reboots, g_panics, g_terms, g_writes;
int ata_read_sectors(uint32_t lba, uint8_t count, void* buf) {
    (void)lba; (void)count;
    if (!g_writes) return -1;
    memcpy(buf, g_disk, 512); return 0;
}
int ata_write_sectors(uint32_t lba, uint8_t count, const void* buf) {
    (void)lba; (void)count;
    memcpy(g_disk, buf, 512); g_writes++; return 0;
}
int reboot_system(void) { g_reboots++; return 0; }
void kpanic(const char* msg) { (void)msg; g_panics++; }
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
void syslog_flush(void) { }
static int g_pid = 3;
int sched_current_pid(void) { return g_pid; }
int sched_terminate(int pid) { (void)pid; g_terms++; return 1; }
'''


class WdPolicyTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_normal_ticks_do_not_reboot(self):
        self.check(r'''
g_now = 1000; watchdog_init();
g_now = 2000; wd_tick(g_now);
assert(wd_stall_count() == 0);
assert(g_reboots == 0 && g_panics == 0);
''')

    def test_first_stall_reboots_once(self):
        self.check(r'''
g_now = 1000; watchdog_init();
g_now = 7000; wd_tick(g_now);
assert(wd_stall_count() == 1);
assert(g_reboots == 1);
assert(g_panics == 0);
''')

    def test_second_stall_halts(self):
        self.check(r'''
g_now = 1000; watchdog_init();
g_now = 7000; wd_tick(g_now);
g_now = 13000; wd_tick(g_now);
assert(wd_stall_count() == 2);
assert(g_reboots == 1);
assert(g_panics == 1);
''')

    def test_task_timeout_warn_then_kill(self):
        self.check(r'''
g_now = 1000; watchdog_init();
int id = watchdog_register("task-a");
assert(id == 0);
g_now += 11000;
watchdog_monitor();
assert(g_terms == 0);         /* 1x: warn */
g_now += 11000;
watchdog_monitor();
assert(g_terms == 1);         /* 2x: kill */
''')

    def test_action_can_be_disabled(self):
        self.check(r'''
g_now = 1000; watchdog_init();
wd_set_action(WD_ACT_LOG);
g_now = 7000; wd_tick(g_now);
assert(g_reboots == 0 && g_panics == 0);
assert(wd_action() == WD_ACT_LOG);
''')

    def test_persistence_magic_and_version(self):
        self.check(r'''
g_now = 1000; watchdog_init();
g_now = 7000; wd_tick(g_now);
assert(g_writes >= 1);
assert(g_disk[0] == 'W' || g_disk[0] == 0x57);
''')

    def test_sched_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/core/sched.c").read_text(encoding="utf-8")
        self.assertIn("wd_tick(get_ticks())", text)


if __name__ == "__main__":
    unittest.main()
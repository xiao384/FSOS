#!/usr/bin/env python3
"""test_syslog_ring.py - K0-T5 结构化双环日志契约。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <stddef.h>
#include "kernel/core/syslog.c"

static uint32_t g_ticks = 1;
uint32_t get_ticks(void) { return g_ticks++; }
int sched_current_pid(void) { return 7; }
int vfs_mkdir(const char* cwd, const char* path, int mode) { (void)cwd; (void)path; (void)mode; return 0; }
int vfs_open(const char* cwd, const char* path, int flags, int mode) { (void)cwd; (void)path; (void)flags; (void)mode; return -1; }
long long vfs_write(int fd, const void* buf, size_t len) { (void)fd; (void)buf; (void)len; return 0; }
int vfs_close(int fd) { (void)fd; return 0; }
void dump_panic(const char* reason, uint32_t vector, uint64_t rip,
                uint64_t rsp, uint64_t cr2, const uint64_t* gpr) {
    (void)reason; (void)vector; (void)rip; (void)rsp; (void)cr2; (void)gpr;
}
'''


class SyslogRingTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_old_read_contract(self):
        self.check(r'''
syslog_init();
syslog(SYSLOG_INFO, "alpha");
syslog(SYSLOG_WARN, "beta");
syslog(SYSLOG_ERROR, "gamma");
assert(syslog_count() == 3);
int level = -1;
char buf[64];
assert(syslog_read(0, &level, buf, sizeof buf) == 5 && !strcmp(buf, "alpha") && level == SYSLOG_INFO);
assert(syslog_read(1, &level, buf, sizeof buf) == 4 && !strcmp(buf, "beta") && level == SYSLOG_WARN);
assert(syslog_read(2, &level, buf, sizeof buf) == 5 && !strcmp(buf, "gamma") && level == SYSLOG_ERROR);
assert(syslog_read(3, &level, buf, sizeof buf) < 0);
''')

    def test_security_ring_survives_info_flood(self):
        self.check(r'''
syslog_init();
for (int i = 0; i < 512; i++) syslog(SYSLOG_SECURITY, "sec-%d", i);
assert(syslog_security_count() == 512);
for (int i = 0; i < 4096 + 512; i++) syslog(SYSLOG_INFO, "info-%d", i);
assert(syslog_count() == 4096);
assert(syslog_security_count() == 512);
uint32_t prev = 0;
for (int i = 0; i < 512; i++) {
    syslog_entry_t e;
    assert(syslog_read_ex(i, 1u << SYSLOG_SECURITY, NULL, &e) == 1);
    assert(e.level == SYSLOG_SECURITY);
    assert(e.seq > prev);
    prev = e.seq;
}
''')

    def test_read_ex_filters_level_and_mod(self):
        self.check(r'''
syslog_init();
syslog_mod_set("net");
syslog(SYSLOG_INFO, "net-info");
syslog_mod_set("fs");
syslog(SYSLOG_INFO, "fs-info");
syslog(SYSLOG_ERROR, "fs-error");
syslog_mod_set("krnl");
syslog(SYSLOG_DEBUG, "dbg");
assert(syslog_count() == 4);
syslog_entry_t e;
assert(syslog_read_ex(0, 1u << SYSLOG_ERROR, NULL, &e) == 1 && !strcmp(e.msg, "fs-error"));
assert(syslog_read_ex(1, 1u << SYSLOG_ERROR, NULL, &e) == 0);
assert(syslog_read_ex(0, 0, "fs", &e) == 1 && !strcmp(e.msg, "fs-info"));
assert(syslog_read_ex(1, 0, "fs", &e) == 1 && !strcmp(e.msg, "fs-error"));
assert(syslog_read_ex(2, 0, "fs", &e) == 0);
assert(syslog_read_ex(0, 0, "net", &e) == 1 && !strcmp(e.msg, "net-info"));
assert(syslog_read_ex(0, 0, "krnl", &e) == 1 && !strcmp(e.msg, "dbg"));
''')

    def test_bss_within_budget(self):
        self.check(r'''
syslog_init();
assert(sizeof(syslog_entry_t) == 64);
assert(syslog_bss_bytes() == (size_t)4096 * 64 + (size_t)512 * 64);
assert(syslog_bss_bytes() <= (size_t)340 * 1024);
''')

    def test_write_latency(self):
        self.check(r'''
syslog_init();
clock_t t0 = clock();
for (int i = 0; i < 1000; i++) syslog(SYSLOG_INFO, "lat-%d", i);
double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
assert(ms < 20.0);
assert(syslog_count() == 1000);
''')

    def test_entry_fields(self):
        self.check(r'''
syslog_init();
g_ticks = 9;
syslog(SYSLOG_INFO, "fields");
syslog_entry_t e;
assert(syslog_read_ex(0, 0, NULL, &e) == 1);
assert(e.ts_us == 9000);
assert(e.cpu == 0 && e.pid == 7);
assert(e.seq == 1);
assert(!strcmp(e.mod, "krnl"));
''')


if __name__ == "__main__":
    unittest.main()
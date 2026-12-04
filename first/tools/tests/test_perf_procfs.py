#!/usr/bin/env python3
"""test_perf_procfs.py - K0-T4 perf 计数与 /proc/<pid>/stat 同源契约。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
PERF_C = (ROOT / "kernel/core/diag_perf.c").read_text(encoding="utf-8")
PROCFS_C = (ROOT / "kernel/core/procfs.c").read_text(encoding="utf-8")


def extract(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include "kernel/core/diag_perf.c"

''' + "\n\n".join((
    extract(PROCFS_C, "static int p_app_s("),
    extract(PROCFS_C, "static int p_app_u64("),
)) + r'''

static int g_self_ppid = 7;

''' + extract(PROCFS_C, "static int gen_pid_stat(") + r'''
'''


class PerfProcfsTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_perf_init_account_read_clear(self):
        self.check(r'''
perf_task_init(3);
perf_account(3, PERF_UTIME, 11);
perf_account(3, PERF_STIME, 5);
perf_account(3, PERF_MINFLT, 2);
perf_account(3, PERF_MAJFLT, 1);
assert(perf_read(3, PERF_UTIME) == 11);
assert(perf_read(3, PERF_STIME) == 5);
assert(perf_read(3, PERF_MINFLT) == 2);
assert(perf_read(3, PERF_MAJFLT) == 1);
uint64_t out[8];
assert(perf_export(3, out, 8) == 8);
assert(out[PERF_UTIME] == 11);
perf_task_clear(3);
assert(perf_read(3, PERF_UTIME) == 0 && perf_read(3, PERF_STIME) == 0);
assert(strcmp(perf_key_name(PERF_SWITCHES), "switches") == 0);
assert(strcmp(perf_key_name(PERF_TRACE_OVERFLOW), "trace_overflow") == 0);
''')

    def test_stat_matches_perf_read(self):
        self.check(r'''
perf_task_init(4);
perf_account(4, PERF_UTIME, 13);
perf_account(4, PERF_STIME, 9);
perf_account(4, PERF_MINFLT, 6);
perf_account(4, PERF_MAJFLT, 2);
char buf[256];
int n = gen_pid_stat(buf, sizeof buf, 4);
assert(n > 0 && n < (int)sizeof buf);
int pid, ppid;
char comm[16], state;
unsigned long long minflt, majflt, utime, stime;
int got = sscanf(buf, "%d %15s %c %d %*d %*d %*d %*d %*d %llu %*llu %llu %*llu %llu %llu",
                 &pid, comm, &state, &ppid, &minflt, &majflt, &utime, &stime);
assert(got == 8);
assert(pid == 4 && ppid == 7 && state == 'R');
assert(minflt == perf_read(4, PERF_MINFLT));
assert(majflt == perf_read(4, PERF_MAJFLT));
assert(utime == perf_read(4, PERF_UTIME));
assert(stime == perf_read(4, PERF_STIME));
''')

    def test_reap_clears_counter(self):
        self.check(r'''
perf_task_init(5);
perf_account(5, PERF_SYSCALLS, 42);
assert(perf_read(5, PERF_SYSCALLS) == 42);
perf_task_clear(5);
assert(perf_read(5, PERF_SYSCALLS) == 0);
perf_task_init(5);
assert(perf_read(5, PERF_SYSCALLS) == 0);
''')

    def test_1000_reads_within_budget(self):
        self.check(r'''
perf_task_init(6);
clock_t t0 = clock();
for (int i = 0; i < 1000; i++) {
    perf_account(6, PERF_SYSCALLS, 1);
    (void)perf_read(6, PERF_SYSCALLS);
}
double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
assert(ms < 100.0);
assert(perf_read(6, PERF_SYSCALLS) == 1000);
''')

    def test_majflt_documented_zero(self):
        notes = (ROOT.parent / "first/build/gates/K0/notes.md").read_text(encoding="utf-8")
        self.assertIn("majflt", notes.lower())
        self.assertIn("perf", notes.lower())


if __name__ == "__main__":
    unittest.main()
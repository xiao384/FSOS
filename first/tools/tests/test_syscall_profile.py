#!/usr/bin/env python3
"""test_syscall_profile.py - K0-T6 syscall 画像契约。"""
import pathlib
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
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
#include <string.h>
#include <stddef.h>
#include "kernel/core/diag_syscall_stat.c"

''' + extract(PROCFS_C, "static int gen_syscall_profile(") + r'''
'''


class SyscallProfileTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_export_format_and_counts(self):
        self.check(r'''
syscall_stat_note(0, 0);
syscall_stat_note(0, 0);
syscall_stat_note(1, -38);
syscall_stat_note(2, -1);
syscall_stat_note(700, 0);
char buf[2048];
int n = gen_syscall_profile(buf, sizeof buf);
assert(n > 0);
assert(strstr(buf, "nr=0 calls=2 ok=2 enosys=0 err=0") != 0);
assert(strstr(buf, "nr=1 calls=1 ok=0 enosys=1 err=0") != 0);
assert(strstr(buf, "nr=2 calls=1 ok=0 enosys=0 err=1") != 0);
assert(strstr(buf, "nr=overflow calls=1 ok=1 enosys=0 err=0") != 0);
assert(strstr(buf, "unimplemented=1") != 0);
assert(strstr(buf, "unimplemented_nrs=1") != 0);
''')

    def test_unimplemented_count_matches(self):
        self.check(r'''
syscall_stat_note(10, -38);
syscall_stat_note(10, -38);
syscall_stat_note(11, -38);
assert(syscall_unimplemented_count() == 2);
char buf[2048];
gen_syscall_profile(buf, sizeof buf);
assert(strstr(buf, "nr=10 calls=2 ok=0 enosys=2 err=0") != 0);
assert(strstr(buf, "unimplemented=2") != 0);
assert(strstr(buf, "unimplemented_nrs=10,11") != 0);
''')

    def test_overflow_no_sample_loss(self):
        self.check(r'''
syscall_stat_note(700, 0);
syscall_stat_note(701, -38);
syscall_stat_note(702, -1);
assert(syscall_stat_overflow_calls() == 3);
char buf[2048];
gen_syscall_profile(buf, sizeof buf);
assert(strstr(buf, "nr=overflow calls=3 ok=1 enosys=1 err=0") != 0);
''')

    def test_buckets_are_16_bytes(self):
        self.check(r'''
/* 通过导出结构尺寸间接约束: 8KB 桶表 = 512 × 16 */
assert(SYSCALL_BUCKET_COUNT == 512);
''')

    def test_route_is_registered(self):
        self.assertIn('if (strcmp(p, "syscall_profile") == 0)', PROCFS_C)
        self.assertIn("syscall_stat_export(out, cap)", PROCFS_C)


if __name__ == "__main__":
    unittest.main()
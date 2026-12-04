#!/usr/bin/env python3
"""test_mount_busy.py - K4-T4 挂载表骨架与阻塞语义。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include "kernel/core/vfs_mount.c"
'''


class MountBusyTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_empty_table_and_blocked_mount(self):
        self.check(r'''
vfs_mount_init();
assert(vfs_mount_count() == 0);
assert(vfs_mount("sda1", "/mnt", 0) == -95);
assert(vfs_mount_count() == 0);
char buf[128];
assert(vfs_mount_list(buf, sizeof buf) > 0);
assert(strstr(buf, "# no mounts") != 0);
''')

    def test_invalid_and_umount_enoent(self):
        self.check(r'''
vfs_mount_init();
assert(vfs_mount(0, "/mnt", 0) == -22);
assert(vfs_mount("sda1", 0, 0) == -22);
assert(vfs_umount("/mnt") == -2);
assert(vfs_mount_is_busy("/mnt") == 0);
''')
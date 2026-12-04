#!/usr/bin/env python3
"""test_par_legacy_fs.py - M0-T8 旧扁平区只读适配契约。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/fs/legacy_fs.c"

static int g_bad_list;
static const uint8_t k_bin[6] = { 1, 0, 2, 0, 3, 4 };

int fs_read_bin_in(uint32_t dir_lba, const char* name, char* buf, int cap) {
    (void)dir_lba;
    if (strcmp(name, "bin") == 0) {
        if (cap < 6) return -1;
        memcpy(buf, k_bin, 6);
        return 6;
    }
    if (strcmp(name, "broken") == 0) return -117;
    return -2;
}
int fs_list_in(uint32_t dir_lba, char names[][FS_NAME_SZ], uint8_t types[], int max) {
    (void)dir_lba; (void)types; (void)max;
    if (g_bad_list) return -117;
    strcpy(names[0], "a");
    strcpy(names[1], "bin");
    return 2;
}
'''


class ParLegacyFsTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_mount_readonly_and_point(self):
        self.check(r'''
assert(legacy_mounted() == 0);
assert(legacy_mount(7000) == 0);
assert(legacy_mounted() == 1);
assert(strcmp(legacy_mount_point(), "/mnt/legacy") == 0);
''')

    def test_read_binary_with_nul(self):
        self.check(r'''
assert(legacy_mount(7000) == 0);
uint8_t out[6];
int n = 0;
assert(legacy_read("bin", out, sizeof out, &n) == 0);
assert(n == 6);
assert(out[0] == 1 && out[1] == 0 && out[2] == 2 && out[3] == 0 && out[4] == 3 && out[5] == 4);
''')

    def test_write_returns_erofs(self):
        self.check(r'''
assert(legacy_mount(7000) == 0);
uint8_t data[4] = {0};
assert(legacy_write("a", data, 4) == -30);
assert(legacy_create("b") == -30);
assert(legacy_unlink("c") == -30);
assert(legacy_rename("d", "e") == -30);
assert(legacy_mkdir("f") == -30);
assert(legacy_write_attempts() == 5);
''')

    def test_invalid_dir_returns_euclean(self):
        self.check(r'''
assert(legacy_mount(7000) == 0);
g_bad_list = 1;
char out[64];
assert(legacy_list(out, sizeof out) == -117);
''')

    def test_list_and_read_missing(self):
        self.check(r'''
assert(legacy_mount(7000) == 0);
char out[64];
assert(legacy_list(out, sizeof out) > 0);
assert(strstr(out, "bin") != 0);
uint8_t buf[8];
int n = 0;
assert(legacy_read("missing", buf, sizeof buf, &n) == -2);
assert(legacy_read("broken", buf, sizeof buf, &n) == -117);
''')

    def test_filesys_constants_untouched(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/core/filesys.c").read_text(encoding="utf-8")
        self.assertIn("int fs_write_in(uint32_t dir_lba, const char* name, const char* data)", text)
        hdr = (root / "kernel/fs/legacy_fs.h").read_text(encoding="utf-8")
        self.assertIn('"/mnt/legacy"', hdr)


if __name__ == "__main__":
    unittest.main()
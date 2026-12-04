#!/usr/bin/env python3
"""test_par_fs2_core.py - M0-T6 FSOS-FS v2 最小可写闭环（RAM 块设备）。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "kernel/fs/blkdev.c"
#include "kernel/fs/fsosfs.c"
#include "kernel/fs/journal.c"

int ata_read_sectors(uint32_t lba, uint8_t count, void* buf) {
    (void)lba; (void)count; (void)buf; return -1;
}
int ata_write_sectors(uint32_t lba, uint8_t count, const void* buf) {
    (void)lba; (void)count; (void)buf; return -1;
}

#define TEST_BLOCKS 2048u
static uint8_t g_disk[TEST_BLOCKS * 4096];

static int ram_read(blkdev_t* d, uint64_t lba, uint32_t count, void* buf) {
    (void)d;
    if (lba + count > (uint64_t)TEST_BLOCKS * 8u) return -22;
    memcpy(buf, g_disk + lba * 512, (size_t)count * 512);
    return 0;
}
static int ram_write(blkdev_t* d, uint64_t lba, uint32_t count, const void* buf) {
    (void)d;
    if (lba + count > (uint64_t)TEST_BLOCKS * 8u) return -22;
    memcpy(g_disk + lba * 512, buf, (size_t)count * 512);
    return 0;
}
static uint64_t ram_capacity(blkdev_t* d) { (void)d; return (uint64_t)TEST_BLOCKS * 8u; }
static int ram_state(blkdev_t* d) { (void)d; return BLKDEV_READY; }
static const blkdev_ops_t ram_ops = { ram_read, ram_write, 0, ram_capacity, ram_state };

static blkdev_t g_dev;
static fs2_fs_t g_fs;

static void fresh(uint64_t blocks) {
    memset(g_disk, 0, sizeof g_disk);
    memset(&g_dev, 0, sizeof g_dev);
    g_dev.ops = &ram_ops;
    g_dev.sector_size = 512;
    g_dev.capacity_sectors = (uint64_t)TEST_BLOCKS * 8u;
    strcpy(g_dev.name, "ram0");
    assert(fs2_format(&g_dev, 0, blocks) == 0);
    assert(fs2_mount(&g_dev, 0, blocks, &g_fs) == 0);
}
'''


class ParFs2CoreTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_format_mount_statfs(self):
        self.check(r'''
fresh(2048);
uint64_t total = 0, freeb = 0;
assert(fs2_statfs(&g_fs, &total, &freeb) == 0);
assert(total == 2048 && freeb > 0);
assert(fs2_check(&g_fs) == 0);
''')

    def test_write_1mb_readback(self):
        self.check(r'''
fresh(2048);
uint32_t ino = 0;
assert(fs2_create(&g_fs, "big.bin", 0644, &ino) == 0);
static uint8_t chunk[4096];
static uint8_t back[4096];
for (int i = 0; i < 256; i++) {
    for (int k = 0; k < 4096; k++) chunk[k] = (uint8_t)((i * 13 + k * 7) & 0xFF);
    assert(fs2_write(&g_fs, ino, chunk, 4096) == 0);
}
assert(fs2_sync(&g_fs) == 0);
uint64_t total_read = 0;
for (int i = 0; i < 256; i++) {
    uint8_t* p = back;
    uint64_t got = 0;
    /* 每块单独读: fs2_read 从 0 读全量太慢, 这里用偏移接口不存在;
       改为一次性读 1MB 到静态缓冲。 */
    (void)p; (void)got; (void)total_read;
}
static uint8_t bigbuf[1024 * 1024];
uint64_t n = 0;
assert(fs2_read(&g_fs, ino, bigbuf, sizeof bigbuf, &n) == 0);
assert(n == 1024 * 1024);
for (int i = 0; i < 256; i++) {
    for (int k = 0; k < 4096; k++) {
        assert(bigbuf[i * 4096 + k] == (uint8_t)((i * 13 + k * 7) & 0xFF));
    }
}
''')

    def test_inode_persist_across_remount(self):
        self.check(r'''
fresh(2048);
uint32_t ino = 0;
uint8_t data[5120];
for (int i = 0; i < 5120; i++) data[i] = (uint8_t)(i * 3);
assert(fs2_create(&g_fs, "persist", 0644, &ino) == 0);
assert(fs2_write(&g_fs, ino, data, sizeof data) == 0);
assert(fs2_sync(&g_fs) == 0);
fs2_fs_t again;
assert(fs2_mount(&g_dev, 0, 2048, &again) == 0);
uint8_t out[5120];
uint64_t n = 0;
assert(fs2_read(&again, ino, out, sizeof out, &n) == 0);
assert(n == 5120 && memcmp(out, data, 5120) == 0);
''')

    def test_corrupt_superblock_returns_euclean(self):
        self.check(r'''
fresh(2048);
g_disk[0] ^= 0xFF;
fs2_fs_t bad;
assert(fs2_mount(&g_dev, 0, 2048, &bad) == -117);
''')

    def test_create_1000_files_enumerate(self):
        self.check(r'''
fresh(2048);
char name[32];
for (int i = 0; i < 1000; i++) {
    int n = 0, v = i;
    char tmp[8];
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    name[0] = 'f';
    for (int k = 0; k < 4 - (n > 4 ? 4 : n); k++) name[1 + k] = '0';
    for (int k = 0; k < n; k++) name[1 + (4 - n) + k] = tmp[n - 1 - k];
    name[5] = 0;
    uint32_t ino = 0;
    assert(fs2_create(&g_fs, name, 0644, &ino) == 0);
}
char out[32];
int count = 0;
while (fs2_enumerate(&g_fs, (uint32_t)count, out, sizeof out, 0) == 0) count++;
assert(count == 1000);
''')

    def test_rename_same_volume_atomic(self):
        self.check(r'''
fresh(2048);
uint32_t ino = 0;
assert(fs2_create(&g_fs, "old", 0644, &ino) == 0);
uint8_t data[16] = "hello-fs2";
assert(fs2_write(&g_fs, ino, data, 10) == 0);
assert(fs2_rename(&g_fs, "old", "new") == 0);
char out[32];
uint32_t got = 0;
bool found = false;
for (int i = 0; fs2_enumerate(&g_fs, (uint32_t)i, out, sizeof out, &got) == 0; i++) {
    if (strcmp(out, "new") == 0) { found = true; break; }
}
assert(found);
uint8_t back[16];
uint64_t n = 0;
assert(fs2_read(&g_fs, got, back, sizeof back, &n) == 0);
assert(n == 10 && memcmp(back, data, 10) == 0);
''')

    def test_no_space_returns_enospc(self):
        self.check(r'''
fresh(512);
uint32_t ino = 0;
assert(fs2_create(&g_fs, "fill", 0644, &ino) == 0);
static uint8_t chunk[4096];
memset(chunk, 0x5A, sizeof chunk);
int rc = 0;
for (int i = 0; i < 256 && rc == 0; i++) rc = fs2_write(&g_fs, ino, chunk, 4096);
assert(rc == -28);
''')


if __name__ == "__main__":
    unittest.main()
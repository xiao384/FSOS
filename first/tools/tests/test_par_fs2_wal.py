#!/usr/bin/env python3
"""test_par_fs2_wal.py - M0-T7 环形日志与挂载重放。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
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

static void fresh(void) {
    memset(g_disk, 0, sizeof g_disk);
    memset(&g_dev, 0, sizeof g_dev);
    g_dev.ops = &ram_ops;
    g_dev.sector_size = 512;
    g_dev.capacity_sectors = (uint64_t)TEST_BLOCKS * 8u;
    strcpy(g_dev.name, "ram0");
    assert(fs2_format(&g_dev, 0, TEST_BLOCKS) == 0);
    assert(fs2_mount(&g_dev, 0, TEST_BLOCKS, &g_fs) == 0);
}

static void put_journal(uint32_t seq, uint32_t target, uint32_t state,
                        uint32_t crc, const uint8_t* data) {
    j_hdr_t h;
    memset(&h, 0, sizeof h);
    h.magic = J_MAGIC; h.seq = seq; h.state = state; h.target = target; h.crc = crc;
    uint8_t hb[FS2_BLOCK_SIZE];
    memset(hb, 0, sizeof hb);
    memcpy(hb, &h, sizeof h);
    assert(fs2_block_write(&g_fs, g_fs.journal_start, hb) == 0);
    if (data) assert(fs2_block_write(&g_fs, g_fs.journal_start + 1, data) == 0);
}
'''


class ParFs2WalTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n    fresh();\n" + body +
              "\nreturn 0;}\n", [])

    def test_replay_committed_without_end(self):
        self.check(r'''
static uint8_t data[FS2_BLOCK_SIZE];
memset(data, 0x5A, sizeof data);
put_journal(1, 100, J_BEGIN, 0, data);
put_journal(1, 100, J_COMMIT, j_crc32(data, FS2_BLOCK_SIZE), 0);
assert(fs2_recover(&g_fs) == 0);
uint8_t out[FS2_BLOCK_SIZE];
assert(fs2_block_read(&g_fs, 100, out) == 0);
assert(memcmp(out, data, FS2_BLOCK_SIZE) == 0);
''')

    def test_discard_uncommitted(self):
        self.check(r'''
static uint8_t data[FS2_BLOCK_SIZE];
memset(data, 0x33, sizeof data);
uint8_t before[FS2_BLOCK_SIZE];
assert(fs2_block_read(&g_fs, 101, before) == 0);
put_journal(1, 101, J_BEGIN, 0, data);
assert(fs2_recover(&g_fs) == 0);
uint8_t out[FS2_BLOCK_SIZE];
assert(fs2_block_read(&g_fs, 101, out) == 0);
assert(memcmp(out, before, FS2_BLOCK_SIZE) == 0);
''')

    def test_replay_idempotent(self):
        self.check(r'''
static uint8_t data[FS2_BLOCK_SIZE];
memset(data, 0x77, sizeof data);
put_journal(1, 102, J_COMMIT, j_crc32(data, FS2_BLOCK_SIZE), data);
put_journal(1, 102, J_COMMIT, j_crc32(data, FS2_BLOCK_SIZE), 0);
assert(fs2_recover(&g_fs) == 0);
uint8_t a[FS2_BLOCK_SIZE], b[FS2_BLOCK_SIZE];
assert(fs2_block_read(&g_fs, 102, a) == 0);
assert(fs2_recover(&g_fs) == 0);
assert(fs2_block_read(&g_fs, 102, b) == 0);
assert(memcmp(a, b, FS2_BLOCK_SIZE) == 0);
''')

    def test_journal_full_returns_enospc(self):
        self.check(r'''
static uint8_t data[FS2_BLOCK_SIZE];
memset(data, 0x11, sizeof data);
put_journal(1, 103, J_BEGIN, 0, data);   /* slot 0 未提交 */
g_fs.journal_seq = 0;
assert(journal_write_block(&g_fs, 103, data) == -28);
''')

    def test_crc_mismatch_refuses_mount(self):
        self.check(r'''
static uint8_t data[FS2_BLOCK_SIZE];
memset(data, 0x99, sizeof data);
put_journal(1, 104, J_COMMIT, j_crc32(data, FS2_BLOCK_SIZE) ^ 1, data);
assert(fs2_recover(&g_fs) == -117);
fs2_fs_t again;
assert(fs2_mount(&g_dev, 0, TEST_BLOCKS, &again) == -117);
''')

    def test_powerloss_5x_consistent(self):
        self.check(r'''
static uint8_t data[FS2_BLOCK_SIZE];
for (int i = 0; i < 5; i++) {
    memset(data, (uint8_t)(0xA0 + i), sizeof data);
    assert(journal_write_block(&g_fs, 105, data) == 0);
}
uint8_t out[FS2_BLOCK_SIZE];
assert(fs2_recover(&g_fs) == 0);
assert(fs2_block_read(&g_fs, 105, out) == 0);
assert(out[0] == (uint8_t)(0xA0 + 4));
''')


if __name__ == "__main__":
    unittest.main()
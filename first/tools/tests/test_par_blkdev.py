#!/usr/bin/env python3
"""test_par_blkdev.py - M0-T4 块设备抽象（宿主 RAM 假设备 + ATA 适配契约）。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/fs/blkdev.c"

static uint8_t g_disk[8 * 512];
static int g_fail_reads;
int ata_read_sectors(uint32_t lba, uint8_t count, void* buf) {
    if (g_fail_reads > 0) { g_fail_reads--; return -1; }
    memcpy(buf, g_disk + lba * 512, (size_t)count * 512);
    return 0;
}
int ata_write_sectors(uint32_t lba, uint8_t count, const void* buf) {
    memcpy(g_disk + lba * 512, buf, (size_t)count * 512);
    return 0;
}

typedef struct { uint8_t mem[2 * 512]; int state; } ram_dev_t;
static int ram_read(blkdev_t* d, uint64_t lba, uint32_t count, void* buf) {
    ram_dev_t* r = (ram_dev_t*)d->priv;
    memcpy(buf, r->mem + lba * 512, (size_t)count * 512);
    return 0;
}
static int ram_write(blkdev_t* d, uint64_t lba, uint32_t count, const void* buf) {
    ram_dev_t* r = (ram_dev_t*)d->priv;
    memcpy(r->mem + lba * 512, buf, (size_t)count * 512);
    return 0;
}
static int ram_flush(blkdev_t* d) { (void)d; return 0; }
static uint64_t ram_capacity(blkdev_t* d) { (void)d; return 2; }
static int ram_state(blkdev_t* d) { return ((ram_dev_t*)d->priv)->state; }
static const blkdev_ops_t ram_ops = {
    ram_read, ram_write, ram_flush, ram_capacity, ram_state
};
'''


class ParBlkdevTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_read_write_roundtrip(self):
        self.check(r'''
ram_dev_t ram; memset(&ram, 0, sizeof ram); ram.state = BLKDEV_READY;
blkdev_t dev; memset(&dev, 0, sizeof dev);
dev.ops = &ram_ops; dev.priv = &ram; dev.sector_size = 512;
strcpy(dev.name, "ram0");
assert(blkdev_register(&dev) == 0);
uint8_t out[512], in[512];
for (int i = 0; i < 512; i++) out[i] = (uint8_t)(i * 7);
assert(blkdev_write(&dev, 0, 1, out) == 0);
memset(in, 0, sizeof in);
assert(blkdev_read(&dev, 0, 1, in) == 0);
assert(memcmp(out, in, 512) == 0);
''')

    def test_out_of_range_returns_einval(self):
        self.check(r'''
ram_dev_t ram; memset(&ram, 0, sizeof ram); ram.state = BLKDEV_READY;
blkdev_t dev; memset(&dev, 0, sizeof dev);
dev.ops = &ram_ops; dev.priv = &ram; dev.sector_size = 512;
strcpy(dev.name, "ram1");
assert(blkdev_register(&dev) == 0);
uint8_t buf[512];
assert(blkdev_read(&dev, 2, 1, buf) == -22);
assert(blkdev_write(&dev, 1, 2, buf) == -22);
assert(blkdev_read(&dev, 0, 0, buf) == -22);
''')

    def test_offline_and_readonly(self):
        self.check(r'''
ram_dev_t ram; memset(&ram, 0, sizeof ram);
blkdev_t dev; memset(&dev, 0, sizeof dev);
dev.ops = &ram_ops; dev.priv = &ram; dev.sector_size = 512;
strcpy(dev.name, "ram2");
assert(blkdev_register(&dev) == 0);
uint8_t buf[512];
ram.state = BLKDEV_OFFLINE;
assert(blkdev_read(&dev, 0, 1, buf) == -19);
assert(blkdev_write(&dev, 0, 1, buf) == -19);
ram.state = BLKDEV_READONLY;
assert(blkdev_write(&dev, 0, 1, buf) == -30);
assert(blkdev_read(&dev, 0, 1, buf) == 0);
''')

    def test_unaligned_bounce_buffer(self):
        self.check(r'''
assert(blkdev_init() == 0);
for (int i = 0; i < 512; i++) g_disk[i] = (uint8_t)(i ^ 0x5A);
uint8_t unaligned[513];
assert(blkdev_read(blkdev_ata(), 0, 1, unaligned + 1) == 0);
assert(memcmp(unaligned + 1, g_disk, 512) == 0);
uint8_t src[513];
for (int i = 0; i < 512; i++) src[i + 1] = (uint8_t)(i + 3);
assert(blkdev_write(blkdev_ata(), 1, 1, src + 1) == 0);
assert(memcmp(g_disk + 512, src + 1, 512) == 0);
''')

    def test_flush_capability_reported(self):
        self.check(r'''
assert(blkdev_init() == 0);
assert((blkdev_ata()->caps & BLKDEV_CAP_NO_FLUSH) != 0);
assert(blkdev_flush(blkdev_ata()) == 0);
''')

    def test_retry_three_times(self):
        self.check(r'''
assert(blkdev_init() == 0);
uint8_t buf[512];
g_fail_reads = 2;
assert(blkdev_read(blkdev_ata(), 0, 1, buf) == 0);
g_fail_reads = 3;
assert(blkdev_read(blkdev_ata(), 0, 1, buf) == -5);
''')

    def test_selftest_and_kernel_wiring(self):
        self.check(r'''
assert(blkdev_init() == 0);
g_disk[510] = 0x55; g_disk[511] = 0xAA;
assert(blkdev_selftest() == 0);
''')
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/core/kernel.c").read_text(encoding="utf-8")
        self.assertIn("blkdev_init()", text)
        self.assertIn("blkdev_selftest()", text)


if __name__ == "__main__":
    unittest.main()
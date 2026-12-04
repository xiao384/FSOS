#!/usr/bin/env python3
"""test_par_part_table.py - M0-T5 分区表解析（raw/MBR/GPT/扩展链）。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/fs/blkdev.c"
#include "kernel/fs/part.c"

/* blkdev.c retains a static ATA backend; satisfy its symbols even though these
 * tests drive the RAM backend directly. */
int ata_read_sectors(uint32_t lba, uint8_t count, void* buf) {
    (void)lba; (void)count; (void)buf; return -1;
}
int ata_write_sectors(uint32_t lba, uint8_t count, const void* buf) {
    (void)lba; (void)count; (void)buf; return -1;
}

#define TEST_CAP 512u
static uint8_t g_disk[TEST_CAP * 512];

typedef struct { int dummy; } ram_t;
static int ram_read(blkdev_t* d, uint64_t lba, uint32_t count, void* buf) {
    (void)d;
    if (lba + count > TEST_CAP) return -22;
    memcpy(buf, g_disk + lba * 512, (size_t)count * 512);
    return 0;
}
static int ram_write(blkdev_t* d, uint64_t lba, uint32_t count, const void* buf) {
    (void)d;
    if (lba + count > TEST_CAP) return -22;
    memcpy(g_disk + lba * 512, buf, (size_t)count * 512);
    return 0;
}
static uint64_t ram_capacity(blkdev_t* d) { (void)d; return TEST_CAP; }
static int ram_state(blkdev_t* d) { (void)d; return BLKDEV_READY; }
static const blkdev_ops_t ram_ops = { ram_read, ram_write, 0, ram_capacity, ram_state };

static blkdev_t g_ram;
static void make_ram(void) {
    memset(g_disk, 0, sizeof g_disk);
    memset(&g_ram, 0, sizeof g_ram);
    g_ram.ops = &ram_ops; g_ram.sector_size = 512;
    g_ram.capacity_sectors = TEST_CAP;
    strcpy(g_ram.name, "ram0");
}

static void put_mbr(uint64_t lba, int slot, uint8_t type,
                    uint32_t start, uint32_t size) {
    uint8_t* s = g_disk + lba * 512;
    s[510] = 0x55; s[511] = 0xAA;
    uint8_t* e = s + 446 + slot * 16;
    e[4] = type;
    e[8] = (uint8_t)start; e[9] = (uint8_t)(start >> 8);
    e[10] = (uint8_t)(start >> 16); e[11] = (uint8_t)(start >> 24);
    e[12] = (uint8_t)size; e[13] = (uint8_t)(size >> 8);
    e[14] = (uint8_t)(size >> 16); e[15] = (uint8_t)(size >> 24);
}

static uint32_t test_crc32(const void* data, uint32_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return ~crc;
}

static void put_gpt_header(uint64_t lba, uint64_t my, uint64_t alt,
                           uint64_t entries_lba, uint32_t entries_crc,
                           int break_crc) {
    uint8_t* h = g_disk + lba * 512;
    memcpy(h, "EFI PART", 8);
    h[8] = 0x00; h[9] = 0x00; h[10] = 0x01; h[11] = 0x00;
    h[12] = 92; h[13] = 0; h[14] = 0; h[15] = 0;
    h[24] = (uint8_t)my; h[25] = (uint8_t)(my >> 8);
    h[26] = (uint8_t)(my >> 16); h[27] = (uint8_t)(my >> 24);
    h[32] = (uint8_t)alt; h[33] = (uint8_t)(alt >> 8);
    h[34] = (uint8_t)(alt >> 16); h[35] = (uint8_t)(alt >> 24);
    h[40] = 34;
    uint64_t last_usable = TEST_CAP - 34;
    h[48] = (uint8_t)last_usable; h[49] = (uint8_t)(last_usable >> 8);
    h[56] = 0x11; h[57] = 0x22;
    h[72] = (uint8_t)entries_lba; h[73] = (uint8_t)(entries_lba >> 8);
    h[80] = 0x80; h[81] = 0x00; h[82] = 0; h[83] = 0;
    h[84] = 0x80; h[85] = 0; h[86] = 0; h[87] = 0;
    h[88] = (uint8_t)entries_crc; h[89] = (uint8_t)(entries_crc >> 8);
    h[90] = (uint8_t)(entries_crc >> 16); h[91] = (uint8_t)(entries_crc >> 24);
    uint32_t crc = test_crc32(h, 92);
    if (break_crc) crc ^= 1;
    h[16] = (uint8_t)crc; h[17] = (uint8_t)(crc >> 8);
    h[18] = (uint8_t)(crc >> 16); h[19] = (uint8_t)(crc >> 24);
}

static const uint8_t esp_guid[16] = {
    0x28,0x73,0x2A,0xC1,0x1F,0xF8,0xD2,0x11,
    0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B
};

static void put_gpt_esp(void) {
    uint8_t* entries = g_disk + 2 * 512;
    memcpy(entries, esp_guid, 16);
    entries[32] = 34;
    entries[40] = 35;
    uint32_t crc = test_crc32(entries, 128 * 128);
    put_mbr(0, 0, 0xEE, 1, TEST_CAP - 1);
    put_gpt_header(1, 1, TEST_CAP - 1, 2, crc, 0);
    put_gpt_header(TEST_CAP - 1, TEST_CAP - 1, 1, 2, crc, 0);
}
'''


class ParPartTableTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n    make_ram();\n" + body +
              "\nreturn 0;}\n", [])

    def test_raw_disk_mode(self):
        self.check(r'''
part_table_t t;
assert(part_probe(&g_ram, &t) == 0);
assert(t.mode == 0 && t.count == 1);
assert(t.entries[0].sectors == TEST_CAP);
''')

    def test_mbr_single_partition(self):
        self.check(r'''
put_mbr(0, 0, 0x83, 1, 1);
part_table_t t;
assert(part_probe(&g_ram, &t) == 0);
assert(t.mode == 1 && t.count == 1);
assert(t.entries[0].type == 0x83 && t.entries[0].start_lba == 1);
''')

    def test_gpt_single_esp(self):
        self.check(r'''
put_gpt_esp();
part_table_t t;
assert(part_probe(&g_ram, &t) == 0);
assert(t.mode == 2 && t.count == 1);
assert(t.entries[0].role == PART_ROLE_ESP);
assert(t.entries[0].start_lba == 34 && t.entries[0].sectors == 2);
assert(t.used_backup == 0);
''')

    def test_gpt_backup_fallback(self):
        self.check(r'''
put_gpt_esp();
put_gpt_header(1, 1, TEST_CAP - 1, 2, test_crc32(g_disk + 2 * 512, 128 * 128), 1);
part_table_t t;
assert(part_probe(&g_ram, &t) == 0);
assert(t.mode == 2 && t.used_backup == 1);
''')

    def test_extended_chain_no_loop(self):
        self.check(r'''
put_mbr(0, 0, 0x05, 2, 1);
put_mbr(2, 0, 0x83, 3, 1);
put_mbr(2, 1, 0x05, 2, 1);      /* 自环 */
part_table_t t;
assert(part_probe(&g_ram, &t) == 0);
assert(t.mode == 1 && t.count == 1);
assert(t.entries[0].start_lba == 3);
''')

    def test_part_open_maps_to_parent(self):
        self.check(r'''
put_mbr(0, 0, 0x83, 1, 1);
uint8_t marker[512];
memset(marker, 0x5A, sizeof marker);
assert(blkdev_write(&g_ram, 1, 1, marker) == 0);
blkdev_t sub;
assert(part_open(&g_ram, 0, &sub) == 0);
uint8_t out[512];
assert(blkdev_read(&sub, 0, 1, out) == 0);
assert(out[0] == 0x5A && out[511] == 0x5A);
''')

    def test_kernel_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/core/kernel.c").read_text(encoding="utf-8")
        # Partition probing is wired via the blkdev abstraction; part.c no
        # longer exports a standalone part_selftest() entry point.
        self.assertIn("blkdev_init()", text)
        self.assertIn("blkdev_selftest()", text)

    def test_blkdev_scan_includes_fs(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "tools/kernel_build.py").read_text(encoding="utf-8")
        self.assertIn('"kernel/fs"', text)


if __name__ == "__main__":
    unittest.main()
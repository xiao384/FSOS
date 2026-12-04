#!/usr/bin/env python3
"""test_dump_format.py - K2-T5 转储结构、CRC 与 serial-only 语义。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#define FSOS_SERIAL_HOST 1
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "kernel/core/diag_dump.c"
#include "kernel/core/diag_dump_read.c"

int syslog_count(void) { return 40; }
int syslog_read(int idx, int* level, char* buf, int bufsz) {
    (void)idx; (void)buf; (void)bufsz;
    if (level) *level = 2;
    return 0;
}
int64_t paging_query(uint64_t vaddr, uint64_t* flags) {
    (void)vaddr;
    if (flags) *flags = 1;   /* PG_PRESENT */
    return 0;
}
'''


class DumpFormatTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_structure_size_and_crc(self):
        self.check(r'''
assert(sizeof(crash_dump_t) <= 4096);
uint8_t stack[256];
memset(stack, 0x5A, sizeof stack);
uint64_t gpr[8];
for (int i = 0; i < 8; i++) gpr[i] = (uint64_t)(0x10 + i);
dump_panic("test", 14, 0x1000, (uint64_t)(uintptr_t)stack, 0x3000, gpr);
const crash_dump_t* d = dump_last();
assert(d->magic == DUMP_MAGIC);
assert(d->ver == DUMP_VER);
assert(d->vector == 14);
assert(strcmp(d->reason, "test") == 0);
assert(d->rip == 0x1000 && d->cr2 == 0x3000);
assert(d->stack_top[0] == 0x5A);
assert(d->gpr[0] == 0x10 && d->gpr[7] == 0x17);
assert(d->log_count == 32);
assert(d->flags == 0x2);
uint32_t saved = d->crc32;
uint32_t calc = dump_crc(d, (uint32_t)sizeof(*d) - sizeof(d->crc32));
assert(saved == calc);
''')

    def test_null_reason_and_stack(self):
        self.check(r'''
dump_panic(0, 0, 0, 0, 0, 0);
const crash_dump_t* d = dump_last();
assert(strcmp(d->reason, "unknown") == 0);
assert(d->stack_top[0] == 0xCC);
''')

    def test_dump_scan_reads_crc(self):
        self.check(r'''
uint8_t stack[256]; memset(stack, 0x5A, sizeof stack);
dump_panic("scan", 14, 0x1000, (uint64_t)(uintptr_t)stack, 0x3000, 0);
assert(dump_scan() == 0);
assert(dump_is_corrupt() == 0);
''')

    def test_dump_scan_corrupt_keeps_bytes(self):
        self.check(r'''
uint8_t stack[256]; memset(stack, 0x5A, sizeof stack);
dump_panic("scan", 14, 0x1000, (uint64_t)(uintptr_t)stack, 0x3000, 0);
crash_dump_t* d = (crash_dump_t*)(uintptr_t)dump_last();
uint32_t before = d->crc32;
d->crc32 ^= 1;
assert(dump_scan() == -1);
assert(dump_is_corrupt() == 1);
assert(d->crc32 == (before ^ 1));   /* 原始字节保留 */
''')

    def test_kpanic_calls_dump(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/core/syslog.c").read_text(encoding="utf-8")
        self.assertIn("dump_panic(msg", text)


if __name__ == "__main__":
    unittest.main()
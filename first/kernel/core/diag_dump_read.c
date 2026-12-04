// diag_dump_read.c - K4-T1 启动期转储自检（当前无数据分区: serial-only）。
//
// 诚实口径: 正常启动没有 panic 时输出 `[dump] none path=serial-only`；
// 有有效转储但 CRC 不符时输出 `[dump] corrupt path=serial-only` 并保留原始字节
// （静态结构不被修改，只置 corrupt 标记）。
#include "diag_dump_read.h"
#include "serial.h"

static int g_corrupt;

static void put_hex(uint32_t v) {
    serial_debug_puts("0x");
    for (int i = 28; i >= 0; i -= 4)
        serial_debug_putc("0123456789ABCDEF"[(v >> i) & 0xF]);
}

int dump_scan(void) {
    const crash_dump_t* d = dump_last();
    g_corrupt = 0;
    if (!d || d->magic != DUMP_MAGIC || d->ver != DUMP_VER) {
        serial_debug_puts("[dump] none path=serial-only\r\n");
        return 0;
    }
    uint32_t calc = dump_crc(d, (uint32_t)sizeof(*d) - sizeof(d->crc32));
    if (calc != d->crc32) {
        g_corrupt = 1;
        serial_debug_puts("[dump] corrupt path=serial-only\r\n");
        return -1;
    }
    serial_debug_puts("[dump] magic=FSDP ver=1 crc=");
    put_hex(d->crc32);
    serial_debug_puts(" path=serial-only\r\n");
    return 0;
}

int dump_read_latest(crash_dump_t* out, int cap) {
    if (!out || cap < (int)sizeof(crash_dump_t)) return -1;
    *out = *dump_last();
    return (int)sizeof(crash_dump_t);
}

int dump_is_corrupt(void) { return g_corrupt; }
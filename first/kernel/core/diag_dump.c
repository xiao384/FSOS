// diag_dump.c - K2-T5 panic 最小转储 (serial-only, D-Q3)
//
// panic 路径禁止 kmalloc：静态 4KB 缓冲 + 直接串口输出。
// 当前无独立数据分区, 不尝试 VFS 落盘, 明确标记 dump=serial-only。
#include "diag_dump.h"
#include "serial.h"
#include "syslog.h"
#include "paging.h"

static crash_dump_t g_dump;

uint32_t dump_crc(const void* data, uint32_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return ~crc;
}

static void put_hex64(uint64_t v) {
    serial_debug_puts("0x");
    for (int i = 60; i >= 0; i -= 4)
        serial_debug_putc("0123456789ABCDEF"[(v >> i) & 0xF]);
}

void dump_panic(const char* reason, uint32_t vector, uint64_t rip,
                uint64_t rsp, uint64_t cr2, const uint64_t* gpr) {
    const char* msg = reason ? reason : "unknown";
    g_dump.magic = DUMP_MAGIC;
    g_dump.ver = DUMP_VER;
    g_dump.flags = 0x2;   /* DUMP_FLAG_SERIAL_ONLY */
    g_dump.vector = vector;
    int i = 0;
    while (msg[i] && i < (int)sizeof(g_dump.reason) - 1) {
        g_dump.reason[i] = msg[i];
        i++;
    }
    g_dump.reason[i] = 0;
    g_dump.rip = rip;
    g_dump.rsp = rsp;
    g_dump.cr2 = cr2;
    for (int k = 0; k < 8; k++) g_dump.gpr[k] = gpr ? gpr[k] : 0;
    uint64_t flags = 0;
    int readable = rsp && (paging_query(rsp & ~0xFFFULL, &flags) >= 0) &&
                   (flags & PG_PRESENT);
    const uint8_t* stack = (const uint8_t*)(uintptr_t)rsp;
    for (int k = 0; k < (int)sizeof(g_dump.stack_top); k++)
        g_dump.stack_top[k] = readable ? stack[k] : 0xCC;

    int total = syslog_count();
    int first = total > (int)(sizeof(g_dump.logs) / sizeof(g_dump.logs[0]))
        ? total - (int)(sizeof(g_dump.logs) / sizeof(g_dump.logs[0])) : 0;
    g_dump.log_count = 0;
    for (int k = first; k < total; k++) {
        int level = 0;
        char line[40];
        if (syslog_read(k, &level, line, sizeof line) < 0) continue;
        dump_log_t* dst = &g_dump.logs[g_dump.log_count++];
        dst->level = (uint32_t)level;
        int n = 0;
        while (line[n] && n < (int)sizeof(dst->msg) - 1) {
            dst->msg[n] = line[n];
            n++;
        }
        dst->msg[n] = 0;
    }
    g_dump.crc32 = 0;
    g_dump.crc32 = dump_crc(&g_dump, (uint32_t)sizeof(g_dump) - sizeof(g_dump.crc32));

    serial_debug_puts("\r\n[dump] reason=");
    serial_debug_puts(g_dump.reason);
    serial_debug_puts(" vector=");
    put_hex64(vector);
    serial_debug_puts(" rip=");
    put_hex64(rip);
    serial_debug_puts(" rsp=");
    put_hex64(rsp);
    serial_debug_puts(" cr2=");
    put_hex64(cr2);
    serial_debug_puts(" logs=");
    serial_debug_puts(g_dump.log_count > 9 ? "many" : "few");
    serial_debug_puts(" crc=");
    put_hex64(g_dump.crc32);
    serial_debug_puts("\r\ndump=serial-only\r\n");
}

const crash_dump_t* dump_last(void) { return &g_dump; }
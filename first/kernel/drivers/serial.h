#ifndef FSOS_SERIAL_H
#define FSOS_SERIAL_H

#include "io.h"

/* Logging must never stall boot or an exception handler on a missing UART. */
static inline void serial_debug_putc(char c) {
    for (unsigned i = 0; i < 0x2000; ++i) {
        if (inb(0x3FD) & 0x20) {
            outb(0x3F8, (uint8_t)c);
            return;
        }
    }
}

/* 字符串输出版本 (逐字符复用上面的超时逻辑)。 */
static inline void serial_debug_puts(const char* s) {
    if (!s) return;
    while (*s) serial_debug_putc(*s++);
}

#endif

// diag_dump.h - K2-T5 最小 panic 转储
#ifndef DIAG_DUMP_H
#define DIAG_DUMP_H

#include <stdint.h>

#define DUMP_MAGIC 0x46534450u   /* "FSDP" */
#define DUMP_VER   1

typedef struct {
    uint32_t level;
    char     msg[40];
} dump_log_t;

typedef struct {
    uint32_t magic;
    uint16_t ver;
    uint16_t flags;
    uint32_t vector;
    char     reason[32];
    uint64_t rip;
    uint64_t rsp;
    uint64_t cr2;
    uint64_t gpr[8];
    uint8_t  stack_top[256];
    uint32_t log_count;
    dump_log_t logs[32];
    uint32_t crc32;
} crash_dump_t;

void dump_panic(const char* reason, uint32_t vector, uint64_t rip,
                uint64_t rsp, uint64_t cr2, const uint64_t* gpr);
uint32_t dump_crc(const void* data, uint32_t len);
const crash_dump_t* dump_last(void);

#endif // DIAG_DUMP_H
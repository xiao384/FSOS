// diag_trace.h - K1-T4 跟踪缓冲
#ifndef DIAG_TRACE_H
#define DIAG_TRACE_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    TRACE_SCHED = 1,
    TRACE_SYSCALL = 2,
    TRACE_IRQ = 3,
    TRACE_EXC = 4,
    TRACE_WQ = 5
} trace_type_t;

#define TRACE_RING 1024

#ifndef TRACE_ENABLED
#define TRACE_ENABLED 1
#endif

void     trace_enable(int on);
int      trace_enabled(void);
void     trace_emit(uint8_t type, int32_t pid, uint64_t arg1, uint64_t arg2);
size_t   trace_export(char* buf, size_t cap);
uint64_t trace_overflow_count(void);
void     trace_reset(void);

#if TRACE_ENABLED
#define trace_point(type, pid, arg1, arg2) trace_emit((type), (pid), (arg1), (arg2))
#else
#define trace_point(type, pid, arg1, arg2) ((void)0)
#endif

#endif // DIAG_TRACE_H
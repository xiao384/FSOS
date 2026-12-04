#ifndef DIAG_PERF_H
#define DIAG_PERF_H

#include <stdint.h>

/* kernel_completion K0-T4: 每任务性能计数 (纯计数, 不做定时采样)。
 * 固定 8 键顺序; 32 任务槽静态存储; 与 /proc/<pid>/stat 同源。 */

typedef enum {
    PERF_SWITCHES = 0,
    PERF_MINFLT,
    PERF_MAJFLT,
    PERF_SYSCALLS,
    PERF_UTIME,
    PERF_STIME,
    PERF_IRQ,
    PERF_TRACE_OVERFLOW,
    PERF_COUNT
} perf_key_t;

#define PERF_TASKS 32

void     perf_task_init(int pid);
void     perf_task_clear(int pid);
void     perf_account(int pid, perf_key_t key, uint64_t delta);
uint64_t perf_read(int pid, perf_key_t key);
int      perf_export(int pid, uint64_t* out, int count);
const char* perf_key_name(perf_key_t key);

#endif
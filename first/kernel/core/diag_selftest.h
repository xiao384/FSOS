#ifndef DIAG_SELFTEST_H
#define DIAG_SELFTEST_H

#include <stddef.h>
#include <stdint.h>

/* kernel_completion K0-T3: 内核自检骨架。
 * 固定 7 项、固定顺序、固定输出; 表为静态 BSS, 禁止 kmalloc。 */

typedef enum {
    SELFTEST_MEMTOPO = 0,
    SELFTEST_PAGING,
    SELFTEST_IRQ,
    SELFTEST_TIMER,
    SELFTEST_KHEAP,
    SELFTEST_DRIVERS,
    SELFTEST_FSMOUNT,
    SELFTEST_COUNT
} selftest_id_t;

typedef enum {
    SELFTEST_OK = 0,
    SELFTEST_FAIL,
    SELFTEST_SKIP
} selftest_status_t;

typedef enum {
    SELFTEST_REASON_OK = 0,
    SELFTEST_REASON_UNSUPPORTED,
    SELFTEST_REASON_NOPERM,
    SELFTEST_REASON_TIMEOUT,
    SELFTEST_REASON_MISMATCH,
    SELFTEST_REASON_NOTREADY,
    SELFTEST_REASON_LEAK
} selftest_reason_t;

typedef struct {
    uint8_t  id;
    uint8_t  status;
    uint8_t  required;
    uint8_t  reason;
    uint32_t elapsed_us;
    uint8_t  reserved[24];
} selftest_record_t;   /* 32B, 7 项 = 224B 静态 */

typedef selftest_status_t (*selftest_probe_fn)(selftest_reason_t* reason);

void selftest_register(selftest_id_t id, int required, selftest_probe_fn fn);
/* Run after the caller's safe STI boundary to verify actual timer IRQ progress.
 * Never enables interrupts; a caller with IF=0 receives timer skip/noperm. */
int  selftest_run(void);                    /* 0 或 -EIO */
const selftest_record_t* selftest_get(selftest_id_t id);
const char* selftest_id_name(selftest_id_t id);
const char* selftest_status_name(selftest_status_t status);
const char* selftest_reason_name(selftest_reason_t reason);
int  selftest_blocked(void);
size_t selftest_export(char* buf, size_t cap);

#endif

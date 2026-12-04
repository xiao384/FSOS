#include "diag_selftest.h"

#include <stddef.h>
#include <stdint.h>

#include "serial.h"
#include "kheap.h"
#include "paging.h"
#include "driver.h"
#include "vfs.h"
#include "idt.h"

#define SELFTEST_EIO (-5)
/* Do not wait on the timer under test to enforce its own deadline. A finite
 * poll budget also lets a stopped/masked PIT fail instead of hanging boot. */
#define SELFTEST_TIMER_POLL_LIMIT 1000000u

static selftest_record_t g_records[SELFTEST_COUNT];
static selftest_probe_fn g_probes[SELFTEST_COUNT];
static int g_blocked;

static const char* const g_id_names[SELFTEST_COUNT] = {
    "memtopo", "paging", "irq", "timer", "kheap", "drivers", "fsmount"
};

static const char* const g_status_names[] = { "ok", "fail", "skip" };
static const char* const g_reason_names[] = {
    "ok", "unsupported", "noperm", "timeout", "mismatch", "notready", "leak"
};

static void selftest_emit(const char* text) {
#ifdef SELFTEST_HOST_TEST
    extern void selftest_host_emit(const char* text);
    selftest_host_emit(text);
#else
    serial_debug_puts(text);
#endif
}

static int selftest_idt_ready(void) {
#ifdef SELFTEST_HOST_TEST
    return 1;
#else
    struct { uint16_t limit; uint64_t base; } __attribute__((packed)) idtr;
    __asm__ volatile("sidt %0" : "=m"(idtr));
    return idtr.base != 0 && idtr.limit >= 0x0FFF;
#endif
}

static selftest_status_t probe_memtopo(selftest_reason_t* reason) {
    size_t used = kheap_used();
    size_t free_total = kheap_free_total();
    if (used == 0 || free_total == 0) {
        *reason = SELFTEST_REASON_NOTREADY;
        return SELFTEST_FAIL;
    }
    *reason = SELFTEST_REASON_OK;
    return SELFTEST_OK;
}

static selftest_status_t probe_paging(selftest_reason_t* reason) {
    /* K0: 以 CR3 就绪为判据。启动页表可能使用大页/非标准层级, paging_query
     * 在部分配置下返回未映射; 权限交集抽查留给 K1 (notes.md 已登记)。 */
    if (paging_get_cr3() == 0) {
        *reason = SELFTEST_REASON_NOTREADY;
        return SELFTEST_FAIL;
    }
    *reason = SELFTEST_REASON_OK;
    return SELFTEST_OK;
}

static selftest_status_t probe_irq(selftest_reason_t* reason) {
    if (!selftest_idt_ready()) {
        *reason = SELFTEST_REASON_NOTREADY;
        return SELFTEST_FAIL;
    }
    *reason = SELFTEST_REASON_OK;
    return SELFTEST_OK;
}

static selftest_status_t probe_timer(selftest_reason_t* reason) {
#ifdef SELFTEST_HOST_TEST
    extern int selftest_host_irq_enabled(void);
    int enabled = selftest_host_irq_enabled();
#else
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0" : "=r"(flags));
    int enabled = (flags & (1u << 9)) != 0;
#endif
    /* This probe must never enable interrupts itself: the caller establishes
     * the safe boot boundary after driver/scheduler initialization. */
    if (!enabled) {
        *reason = SELFTEST_REASON_NOPERM;
        return SELFTEST_SKIP;
    }
    uint32_t start = get_ticks();
    for (unsigned i = 0; i < SELFTEST_TIMER_POLL_LIMIT; i++) {
        uint32_t elapsed = get_ticks() - start;
        if (elapsed != 0) {
            /* Unsigned subtraction accepts a normal UINT32_MAX -> 0 wrap,
             * while a backwards counter is not evidence of clock progress. */
            if (elapsed > 0x7FFFFFFFu) {
                *reason = SELFTEST_REASON_MISMATCH;
                return SELFTEST_FAIL;
            }
            *reason = SELFTEST_REASON_OK;
            return SELFTEST_OK;
        }
        __asm__ volatile("pause");
    }
    *reason = SELFTEST_REASON_TIMEOUT;
    return SELFTEST_FAIL;
}

static selftest_status_t probe_kheap(selftest_reason_t* reason) {
    size_t used = kheap_used();
    size_t free_total = kheap_free_total();
    if (used == 0 || free_total == 0) {
        *reason = SELFTEST_REASON_NOTREADY;
        return SELFTEST_FAIL;
    }
    if (kheap_leak_tag(64 * 1024, NULL) >= 0) {
        *reason = SELFTEST_REASON_LEAK;
        return SELFTEST_FAIL;
    }
    *reason = SELFTEST_REASON_OK;
    return SELFTEST_OK;
}

static selftest_status_t probe_drivers(selftest_reason_t* reason) {
    if (drv_count() <= 0) {
        *reason = SELFTEST_REASON_NOTREADY;
        return SELFTEST_FAIL;
    }
    *reason = SELFTEST_REASON_OK;
    return SELFTEST_OK;
}

static selftest_status_t probe_fsmount(selftest_reason_t* reason) {
    char buf[256];
    int n = vfs_getdents("/", "/", buf, sizeof buf);
    if (n <= 0) {
        *reason = SELFTEST_REASON_NOTREADY;
        return SELFTEST_FAIL;
    }
    *reason = SELFTEST_REASON_OK;
    return SELFTEST_OK;
}

const char* selftest_id_name(selftest_id_t id) {
    if ((unsigned)id >= SELFTEST_COUNT) return "unknown";
    return g_id_names[id];
}

const char* selftest_status_name(selftest_status_t status) {
    if ((unsigned)status > SELFTEST_SKIP) return "fail";
    return g_status_names[status];
}

const char* selftest_reason_name(selftest_reason_t reason) {
    if ((unsigned)reason > SELFTEST_REASON_LEAK) return "mismatch";
    return g_reason_names[reason];
}

void selftest_register(selftest_id_t id, int required, selftest_probe_fn fn) {
    if ((unsigned)id >= SELFTEST_COUNT || !fn) return;
    g_probes[id] = fn;
    g_records[id].required = required ? 1 : 0;
}

static void selftest_build_line(char* out, size_t cap, const selftest_record_t* record) {
    const char* name = selftest_id_name((selftest_id_t)record->id);
    const char* status = selftest_status_name((selftest_status_t)record->status);
    const char* reason = selftest_reason_name((selftest_reason_t)record->reason);
    size_t n = 0;
    const char* prefix = "[selftest] name=";
    while (*prefix && n + 1 < cap) out[n++] = *prefix++;
    while (*name && n + 1 < cap) out[n++] = *name++;
    const char* mid = " status=";
    while (*mid && n + 1 < cap) out[n++] = *mid++;
    while (*status && n + 1 < cap) out[n++] = *status++;
    const char* tail = " reason=";
    while (*tail && n + 1 < cap) out[n++] = *tail++;
    while (*reason && n + 1 < cap) out[n++] = *reason++;
    if (n + 2 < cap) { out[n++] = '\r'; out[n++] = '\n'; }
    out[n] = '\0';
}

int selftest_run(void) {
    static const int required[SELFTEST_COUNT] = { 1, 1, 1, 1, 0, 0, 0 };
    static selftest_probe_fn const defaults[SELFTEST_COUNT] = {
        probe_memtopo, probe_paging, probe_irq, probe_timer,
        probe_kheap, probe_drivers, probe_fsmount
    };
    char line[64];
    int result = 0;

    g_blocked = 0;
    for (int i = 0; i < SELFTEST_COUNT; i++) {
        g_records[i].id = (uint8_t)i;
        g_records[i].status = SELFTEST_OK;
        g_records[i].required = (uint8_t)required[i];
        g_records[i].reason = SELFTEST_REASON_OK;
        g_records[i].elapsed_us = 0;
        if (!g_probes[i]) g_probes[i] = defaults[i];
    }

    for (int i = 0; i < SELFTEST_COUNT; i++) {
        selftest_reason_t reason = SELFTEST_REASON_OK;
        uint32_t t0 = get_ticks();
        selftest_status_t status = g_probes[i](&reason);
        uint32_t t1 = get_ticks();
        if ((unsigned)reason > SELFTEST_REASON_NOTREADY) reason = SELFTEST_REASON_MISMATCH;
        if (status == SELFTEST_SKIP &&
            reason != SELFTEST_REASON_UNSUPPORTED &&
            reason != SELFTEST_REASON_NOPERM &&
            reason != SELFTEST_REASON_TIMEOUT) {
            status = SELFTEST_FAIL;
            reason = SELFTEST_REASON_MISMATCH;
        }
        g_records[i].status = (uint8_t)status;
        g_records[i].reason = (uint8_t)reason;
        g_records[i].elapsed_us = (t1 - t0) * 1000u;
        selftest_build_line(line, sizeof line, &g_records[i]);
        selftest_emit(line);

        if (status == SELFTEST_FAIL) {
            if (g_records[i].required) {
                g_blocked = 1;
                result = SELFTEST_EIO;
            } else {
                selftest_emit("[degrade] non-required selftest failed\r\n");
            }
        }
    }
    return result;
}

const selftest_record_t* selftest_get(selftest_id_t id) {
    if ((unsigned)id >= SELFTEST_COUNT) return 0;
    return &g_records[id];
}

int selftest_blocked(void) { return g_blocked; }

size_t selftest_export(char* buf, size_t cap) {
    if (!buf || cap == 0) return 0;
    size_t used = 0;
    char line[64];
    for (int i = 0; i < SELFTEST_COUNT; i++) {
        selftest_build_line(line, sizeof line, &g_records[i]);
        size_t n = 0;
        while (line[n] && used + 1 < cap) buf[used++] = line[n++];
    }
    buf[used] = '\0';
    return used;
}

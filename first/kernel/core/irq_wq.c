// irq_wq.c - K2-T6 延迟工作队列: ISR 只登记, tick 尾部有界 drain。
#include "irq_wq.h"
#ifdef IRQ_WQ_HOST_TEST
static uint64_t irq_save(void) { return 0; }
static void irq_restore(uint64_t flags) { (void)flags; }
#else
#include "cpu.h"
#endif
#include "serial.h"

extern uint32_t get_ticks(void);

#define WQ_SLOTS 64
#define WQ_LAT_BUCKETS 16

typedef struct {
    wq_fn_t  fn;
    void*    arg;
    uint32_t posted_ms;
} wq_item_t;

static wq_item_t g_q[WQ_SLOTS];
static int      g_head;
static int      g_count;
static uint64_t g_drop;
static uint32_t g_lat[WQ_LAT_BUCKETS];
static int      g_warned;

int wq_post(wq_fn_t fn, void* arg) {
    if (!fn) return -22;   /* -EINVAL */
    uint64_t flags = irq_save();
    if (g_count >= WQ_SLOTS) {
        g_drop++;
        irq_restore(flags);
        if (!g_warned) {
            g_warned = 1;
            serial_debug_puts("[wq] full, drop counted\r\n");
        }
        return -28;        /* -ENOSPC */
    }
    int idx = (g_head + g_count) % WQ_SLOTS;
    g_q[idx].fn = fn;
    g_q[idx].arg = arg;
    g_q[idx].posted_ms = get_ticks();
    g_count++;
    irq_restore(flags);
    return 0;
}

int wq_drain_budget(int budget) {
    if (budget <= 0) return 0;
    int n = 0;
    while (n < budget) {
        uint64_t flags = irq_save();
        if (!g_count) { irq_restore(flags); break; }
        wq_item_t item = g_q[g_head];
        g_head = (g_head + 1) % WQ_SLOTS;
        g_count--;
        irq_restore(flags);

        uint32_t dt = get_ticks() - item.posted_ms;
        int bucket = dt > (WQ_LAT_BUCKETS - 1) ? (WQ_LAT_BUCKETS - 1) : (int)dt;
        g_lat[bucket]++;
        item.fn(item.arg);
        n++;
    }
    return n;
}

int wq_pending(void) { return g_count; }

uint64_t wq_drop_count(void) { return g_drop; }

uint64_t wq_latency_p95_us(void) {
    uint64_t total = 0;
    for (int i = 0; i < WQ_LAT_BUCKETS; i++) total += g_lat[i];
    if (total < 100) return 0;   /* 样本不足: 明确返回 0, 不伪造 */
    uint64_t target = (total * 95 + 99) / 100;
    uint64_t seen = 0;
    for (int i = 0; i < WQ_LAT_BUCKETS; i++) {
        seen += g_lat[i];
        if (seen >= target) return (uint64_t)i * 1000;
    }
    return (uint64_t)(WQ_LAT_BUCKETS - 1) * 1000;
}
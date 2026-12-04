// irq_wq.h - K2-T6 延迟工作队列
#ifndef IRQ_WQ_H
#define IRQ_WQ_H

#include <stdint.h>

typedef void (*wq_fn_t)(void* arg);

int      wq_post(wq_fn_t fn, void* arg);
int      wq_drain_budget(int budget);
int      wq_pending(void);
uint64_t wq_drop_count(void);
uint64_t wq_latency_p95_us(void);

#endif // IRQ_WQ_H
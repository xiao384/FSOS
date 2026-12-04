// arch_timer.h - K2-T3 定时源探测与选择
#ifndef ARCH_TIMER_H
#define ARCH_TIMER_H

#include <stdint.h>

typedef enum {
    TIMER_PIT = 0,
    TIMER_LAPIC,
    TIMER_HPET
} timer_src_t;

int         timer_init(void);
// 切换调度 tick 到 LAPIC 周期定时器 (默认仍为 PIT; 返回 0 成功)。
int         timer_use_lapic(void);
timer_src_t timer_source(void);
const char* timer_name(void);
uint64_t    timer_ticks_ms(void);

#endif // ARCH_TIMER_H
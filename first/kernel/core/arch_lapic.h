// arch_lapic.h - 单核 LAPIC 探测与周期定时器
#ifndef ARCH_LAPIC_H
#define ARCH_LAPIC_H

#include <stdint.h>

int      lapic_init(void);
int      lapic_available(void);
uint32_t lapic_id(void);

// 周期定时器 (可选调度源); handler 为 tick 回调 (与 pit_handler 同语义)。
int      lapic_timer_init(uint32_t hz, void (*handler)(void));
int      lapic_timer_enabled(void);
void     lapic_timer_handler(void);

#endif // ARCH_LAPIC_H

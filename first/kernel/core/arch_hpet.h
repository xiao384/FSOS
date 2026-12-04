// arch_hpet.h - K2-T1 HPET 探测与计数读取
#ifndef ARCH_HPET_H
#define ARCH_HPET_H

#include <stdint.h>

int      hpet_init(void);
int      hpet_available(void);
uint64_t hpet_period_fs(void);
uint64_t hpet_ticks_ms(void);

#endif // ARCH_HPET_H
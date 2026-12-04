// arch_hpet.c - K2-T1 HPET 探测（MMIO 在 3-4GB 恒等映射窗口内）
//
// 只探测与读取计数器，不注入比较器中断（当前无 IOAPIC 路由，保持 PIT 为调度 tick）。
#include "arch_hpet.h"

#define HPET_BASE        0xFED00000ULL
#define HPET_REG_CAP     0x00
#define HPET_REG_PERIOD  0x04
#define HPET_REG_COUNTER 0xF0

static volatile uint8_t* g_hpet;
static uint64_t g_period_fs;

int hpet_init(void) {
    g_hpet = 0;
    g_period_fs = 0;
    volatile uint8_t* base = (volatile uint8_t*)(uintptr_t)HPET_BASE;
    uint64_t cap = *(volatile uint64_t*)(base + HPET_REG_CAP);
    uint64_t period = *(volatile uint64_t*)(base + HPET_REG_PERIOD);
    if (period == 0 || period == 0xFFFFFFFFULL) return -19;   /* -ENODEV */
    if ((cap & 0xFFFF) == 0xFFFF || (cap & 0xFFFF) == 0) return -19;
    g_hpet = base;
    g_period_fs = period;
    return 0;
}

int hpet_available(void) {
    return g_hpet != 0;
}

uint64_t hpet_period_fs(void) {
    return g_period_fs;
}

uint64_t hpet_ticks_ms(void) {
    if (!g_hpet || !g_period_fs) return 0;
    uint64_t counter = *(volatile uint64_t*)(g_hpet + HPET_REG_COUNTER);
    return (counter * g_period_fs) / 1000000000000ULL;
}
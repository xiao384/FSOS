// arch_timer.c - K2-T3 定时源探测与选择
//
// 现状约束（Q2 单核 + 无 IOAPIC 路由）：HPET/LAPIC 只做探测与计数器读取，
// 调度 tick 仍由 PIT IRQ0 驱动；不切换中断源，避免双源 tick（KR9）。
#include "arch_timer.h"
#include "arch_hpet.h"
#include "arch_lapic.h"
#include "idt.h"
#include "serial.h"

static timer_src_t g_src = TIMER_PIT;
static int g_hpet_ok;
static int g_lapic_ok;
static int g_degraded;

int timer_init(void) {
    g_hpet_ok = (hpet_init() == 0);
    g_lapic_ok = (lapic_init() == 0);
    g_src = TIMER_PIT;
    serial_debug_puts("\r\n[timer] probe hpet=");
    serial_debug_puts(g_hpet_ok ? "1" : "0");
    serial_debug_puts(" lapic=");
    serial_debug_puts(g_lapic_ok ? "1" : "0");
    serial_debug_puts("\r\ntimer=pit\r\n");
    if (!g_hpet_ok && !g_degraded) {
        g_degraded = 1;
        serial_debug_puts("[degrade] feature=timer src=pit reason=nohpet\r\n");
    }
    return 0;
}

timer_src_t timer_source(void) {
    return g_src;
}

const char* timer_name(void) {
    if (g_src == TIMER_HPET) return "hpet";
    if (g_src == TIMER_LAPIC) return "lapic";
    return "pit";
}

uint64_t timer_ticks_ms(void) {
    if (g_hpet_ok) return hpet_ticks_ms();
    return 0;
}

// 显式切换调度 tick 到 LAPIC 周期定时器 (PIT 仍保留但屏蔽 IRQ0, 避免双源)。
// 返回 0 成功; -ENODEV 表示 LAPIC 不可用; 其它负值见 lapic_timer_init。
int timer_use_lapic(void) {
    if (!g_lapic_ok) return -19;
    int rc = lapic_timer_init(1000, pit_handler);
    if (rc != 0) return rc;
    irq_disable(0);            // 屏蔽 PIT IRQ0, 只保留 LAPIC tick
    g_src = TIMER_LAPIC;
    serial_debug_puts("\r\n[timer] switched to lapic periodic timer\r\n");
    return 0;
}
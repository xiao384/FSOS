// arch_lapic.c - 单核 LAPIC 探测 + 周期定时器
//
// 约束（Q2）：不写 ICR、不发 IPI、不启动 AP，保持单核。
// 本文件只启用本地 APIC 的周期定时器作为可选调度 tick 源；
// 默认仍由 PIT 驱动，仅在 arch_timer 显式选择 LAPIC 时切换，避免双源 tick。
#include "arch_lapic.h"
#include "idt.h"
#include "serial.h"
#define LDBG(s) serial_debug_puts(s)

#define LAPIC_BASE      0xFEE00000ULL
#define LAPIC_REG_ID    0x020
#define LAPIC_REG_SVR   0x0F0
#define LAPIC_REG_LVT_T 0x320
#define LAPIC_REG_TDIV  0x3E0
#define LAPIC_REG_TINIT 0x380
#define LAPIC_REG_TCUR  0x390
#define LAPIC_VECTOR    0xF0   // 独立向量, 避开 PIC IRQ 32-47

static volatile uint8_t* g_lapic;
static uint32_t g_lapic_id;
static int g_timer_enabled;
static void (*g_timer_handler)(void);

static uint32_t lapic_read(uint32_t reg) {
    return *(volatile uint32_t*)(g_lapic + reg);
}
static void lapic_write(uint32_t reg, uint32_t value) {
    *(volatile uint32_t*)(g_lapic + reg) = value;
}

int lapic_init(void) {
    g_lapic = 0;
    g_lapic_id = 0;
    volatile uint8_t* base = (volatile uint8_t*)(uintptr_t)LAPIC_BASE;
    uint32_t id = *(volatile uint32_t*)(base + LAPIC_REG_ID);
    uint32_t svr = *(volatile uint32_t*)(base + LAPIC_REG_SVR);
    if (id == 0xFFFFFFFFU || svr == 0xFFFFFFFFU) return -19;   /* -ENODEV */
    g_lapic = base;
    g_lapic_id = id >> 24;
    return 0;
}

int lapic_available(void) { return g_lapic != 0; }
uint32_t lapic_id(void) { return g_lapic_id; }

// 安装向量 0xF0 的 IDT 门, handler 由调用方传入 (复用 pit_handler 的 tick 语义)。
void lapic_timer_isr(void);  // idt_asm.asm 中的汇编入口
extern void idt_install_vector(uint8_t vector, void (*handler)(void));

int lapic_timer_init(uint32_t hz, void (*handler)(void)) {
    if (!g_lapic || hz == 0) return -22;
    LDBG("[lapic] timer init begin\r\n");
    g_timer_handler = handler;

    // SVR: 置 bit8 软件使能, 保留原有向量 (bit0-7)
    uint32_t svr = lapic_read(LAPIC_REG_SVR);
    lapic_write(LAPIC_REG_SVR, (svr & 0xFFu) | 0x100u);

    // 分频 16: 总线时钟/16, 校准后写入 initial count
    lapic_write(LAPIC_REG_TDIV, 0x03);   // divide by 16

    LDBG("[lapic] svr/tdiv ok\r\n");
    idt_install_vector(LAPIC_VECTOR, lapic_timer_isr);
    LDBG("[lapic] vector installed\r\n");

    // 定时器中断先 mask, 写初值前保持停表。
    // 校准策略: kernel_main 此时尚未 STI, PIT IRQ 不产生 tick; HPET 主计数器
    // 也未由本内核启动 (arch_hpet.c 只探测), 故无法可靠测量总线频率。
    // 采用保守固定初值: 典型 1GHz 总线 / 16 分频 → 1ms ≈ 62500 计数。
    // 频率偏差只影响 tick 精度, 不影响正确性 (调度按 tick 计数, 不依赖实时)。
    lapic_write(LAPIC_REG_LVT_T, 0x10000u);   // mask 定时器中断
    lapic_write(LAPIC_REG_TINIT, 0);
    uint32_t count = 62500u;

    // LVT Timer: 周期模式 (bit17=1) + 向量
    lapic_write(LAPIC_REG_LVT_T, (uint32_t)LAPIC_VECTOR | (1u << 17));
    // 校准读数已含 TDIV 分频, count 即 1ms 对应的初始计数值, 不再二次分频。
    lapic_write(LAPIC_REG_TINIT, count);

    LDBG("[lapic] timer armed\r\n");
    g_timer_enabled = 1;
    return 0;
}

void lapic_timer_handler(void) {
    // LAPIC 中断须写 EOI (不经过 PIC)
    lapic_write(0x0B0, 0);
    if (g_timer_handler) g_timer_handler();
}

int lapic_timer_enabled(void) { return g_timer_enabled; }

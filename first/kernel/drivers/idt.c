// idt.c - IDT / PIC / PIT 实现 (32/64 位通用, 64 位下用 16 字节门)
#include "idt.h"
#include "serial.h"
#include "io.h"
#include "gfx.h"    // gfx_gop_present(): legacy mode13h compatibility presenter
#include "sched.h"  // 阶段 2: 时钟中断驱动调度
#include "syslog.h" // 异常现场审计 (安全/稳定支柱)
#include "paging.h" // 故障诊断: 查询故障页映射标志
#include "gdt.h"    // gdt_get_ist(): #DF/NMI 的 IST 专用栈是否已就绪
#include "diag_trace.h"  // K1-T4 跟踪点
#include "mm_guard.h"    // K1-T3 内核栈守卫页
#include "irq_nmi.h"     // K2-T4 NMI 处置
#include "recover_policy.h"  // K4-T3 ring0 软恢复判定
#include <stdint.h>

// 外部 ISR 桩 (由 idt_asm.asm 提供)
extern void isr0(void);   extern void isr1(void);   extern void isr2(void);   extern void isr3(void);
extern void isr4(void);   extern void isr5(void);   extern void isr6(void);   extern void isr7(void);
extern void isr8(void);   extern void isr9(void);   extern void isr10(void);  extern void isr11(void);
extern void isr12(void);  extern void isr13(void);  extern void isr14(void);  extern void isr15(void);
extern void isr16(void);  extern void isr17(void);  extern void isr18(void);  extern void isr19(void);
extern void isr20(void);  extern void isr21(void);  extern void isr22(void);  extern void isr23(void);
extern void isr24(void);  extern void isr25(void);  extern void isr26(void);  extern void isr27(void);
extern void isr28(void);  extern void isr29(void);  extern void isr30(void);  extern void isr31(void);
extern void irq0(void);   extern void irq1(void);   extern void irq2(void);   extern void irq3(void);
extern void irq4(void);   extern void irq5(void);   extern void irq6(void);   extern void irq7(void);
extern void irq8(void);   extern void irq9(void);   extern void irq10(void);  extern void irq11(void);
extern void irq12(void);  extern void irq13(void);  extern void irq14(void);  extern void irq15(void);

// 64 位 IDT 门 (16 字节) —— 也兼容 32 位编译 (offset_high 用 0)
typedef struct {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} __attribute__((packed)) idt_gate_t;

typedef struct {
    uint16_t limit;
    uintptr_t base;      // 32 位下 4 字节, 64 位下 8 字节
} __attribute__((packed)) idtr_t;

static idt_gate_t g_idt[256];
static idtr_t     g_idtr;
static void (*g_irq_handlers[16])(void) = {0};
static volatile uint32_t g_ticks = 0;

// 安装一个中断门。ist = 0 -> 不使用 IST(中断栈表), 一律用当前栈
// (从 ring3 进入时由 TSS.rsp0 提供内核栈)。
//
// IST 使用约定 (与 kernel/core/gdt.c 配合, 两处必须一致):
//   向量 8 (#DF 双重故障) 与向量 2 (NMI) 使用 IST1 (门描述符里的 ist=1)。
//   这样即使当前内核栈已损坏 (栈溢出 / 坏 rsp), 这两个异常仍能在 gdt.c 提供的
//   专用栈上运行, 从而打印寄存器现场后停机, 而不是三连故障重启、现场全丢。
//   ⚠️ 只有在 gdt_get_ist(0) != 0 (即 gdt_init 已填好 TSS.ist[0]) 时才允许置 1;
//   否则异常会带着 rsp=0 跳转 -> 立即三连故障。kernel_main 的顺序
//   (kheap_init -> gdt_init -> ... -> drv_init_all) 满足该前提, idt_init 中
//   仍显式再检查一次, 使"两处一起改"这一前提不会被静默破坏。
static void idt_set_gate_ist(uint8_t n, uintptr_t handler, uint16_t sel, uint8_t type, uint8_t ist) {
    g_idt[n].offset_low  = (uint16_t)(handler & 0xFFFF);
    g_idt[n].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    g_idt[n].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    g_idt[n].selector    = sel;
    g_idt[n].ist         = (uint8_t)(ist & 0x7);   // 3 位: 0=不用 IST, 1=IST1 ...
    g_idt[n].type_attr   = 0x80 | type;  // P=1, DPL=0
    g_idt[n].reserved    = 0;
}

static void idt_set_gate(uint8_t n, uintptr_t handler, uint16_t sel, uint8_t type) {
    idt_set_gate_ist(n, handler, sel, type, 0);
}

static void set_isr(uint8_t n, void (*handler)(void)) {
    idt_set_gate(n, (uintptr_t)handler, 0x08, IDT_GATE_INTERRUPT);
}

// 供 LAPIC 等不经过 PIC 的设备安装专用向量门 (如向量 0xF0)。
void idt_install_vector(uint8_t vector, void (*handler)(void)) {
    set_isr(vector, handler);
}

static void set_irq(uint8_t n, void (*handler)(void)) {
    set_isr(n, handler);
}

void idt_init(void) {
    // CPU 异常 0-31
    set_isr(0,  isr0);   set_isr(1,  isr1);   set_isr(2,  isr2);   set_isr(3,  isr3);
    set_isr(4,  isr4);   set_isr(5,  isr5);   set_isr(6,  isr6);   set_isr(7,  isr7);
    set_isr(8,  isr8);   set_isr(9,  isr9);   set_isr(10, isr10);  set_isr(11, isr11);
    set_isr(12, isr12);  set_isr(13, isr13);  set_isr(14, isr14);  set_isr(15, isr15);
    set_isr(16, isr16);  set_isr(17, isr17);  set_isr(18, isr18);  set_isr(19, isr19);
    set_isr(20, isr20);  set_isr(21, isr21);  set_isr(22, isr22);  set_isr(23, isr23);
    set_isr(24, isr24);  set_isr(25, isr25);  set_isr(26, isr26);  set_isr(27, isr27);
    set_isr(28, isr28);  set_isr(29, isr29);  set_isr(30, isr30);  set_isr(31, isr31);

    // #DF(8) 与 NMI(2) 改挂 IST1 (gdt.c 提供的专用栈)。
    // 仅在 TSS.ist[0] 已就绪时才置 1: 若为 0 就置 1, 异常会带 rsp=0 跳转 -> 立即三连故障。
    if (gdt_get_ist(0) != 0) {
        idt_set_gate_ist(8, (uintptr_t)isr8, 0x08, IDT_GATE_INTERRUPT, 1);
        idt_set_gate_ist(2, (uintptr_t)isr2, 0x08, IDT_GATE_INTERRUPT, 1);
        serial_debug_puts("[idt] #DF/NMI on IST1 (dedicated stack)\r\n");
    }

    // IRQ 0-15 重映射到 32-47
    set_irq(32, irq0);   set_irq(33, irq1);   set_irq(34, irq2);   set_irq(35, irq3);
    set_irq(36, irq4);   set_irq(37, irq5);   set_irq(38, irq6);   set_irq(39, irq7);
    set_irq(40, irq8);   set_irq(41, irq9);   set_irq(42, irq10);  set_irq(43, irq11);
    set_irq(44, irq12);  set_irq(45, irq13);  set_irq(46, irq14);  set_irq(47, irq15);

    g_idtr.limit = sizeof(g_idt) - 1;
    g_idtr.base  = (uintptr_t)&g_idt;

    __asm__ volatile("lidt %0" :: "m"(g_idtr));
}

void pic_init(void) {
    // ICW1: 开始初始化，级联
    outb(PIC1_CMD, 0x11);
    outb(PIC2_CMD, 0x11);

    // ICW2: 重映射向量基址
    outb(PIC1_DATA, IRQ0_VEC);
    outb(PIC2_DATA, IRQ8_VEC);

    // ICW3: 级联连接
    outb(PIC1_DATA, 0x04);  // IRQ2 连接从片
    outb(PIC2_DATA, 0x02);  // 从片连接到主片 IRQ2

    // ICW4: 8086 模式
    outb(PIC1_DATA, 0x01);
    outb(PIC2_DATA, 0x01);

    // OCW1: 先屏蔽所有中断
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

void irq_enable(uint8_t irq) {
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    uint8_t  mask = inb(port);
    mask &= ~(1 << (irq & 7));
    outb(port, mask);
}

void irq_disable(uint8_t irq) {
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    uint8_t  mask = inb(port);
    mask |= (1 << (irq & 7));
    outb(port, mask);
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

void irq_register(uint8_t irq, void (*handler)(void)) {
    if (irq < 16) g_irq_handlers[irq] = handler;
}

static void exception_dump(uint32_t vector, uint32_t eip, uint32_t cs, uint32_t eflags);
extern uint64_t g_exc_cr2;   // isr_common 捕获的 #PF 故障线性地址
// isr_common 捕获的中断帧: [0]=vector [1]=err [2]=rip [3]=cs [4]=rflags [5]=rsp [6]=ss
extern uint64_t g_exc_frame[7];
// 捕获的通用寄存器: 0..14 = r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rbx,rdx,rcx,rax
extern uint64_t g_exc_gpr[15];
// 串口诊断输出 (定义在本文件下方)
static void exc_puts(const char* s);
static void exc_puthex(uint32_t v);
static void exc_puthex64(uint64_t v);
static void exc_putbytes(const uint8_t* p, int n);

// 由汇编 ISR/IRQ 桩调用的通用处理函数
// 参数: vector, eip, cs, eflags (由 idt_asm.asm 的 isr_common 压入)
void idt_dispatch(uint32_t vector, uint32_t eip, uint32_t cs, uint32_t eflags) {
    // 调试: 来自 ring3 的中断帧 (rip/cs/ss)。
    // 只在前 4 次或 SS 不是 0x1B (SYSRET 未补 RPL 的典型症状) 时打印, 避免每 tick 刷屏。
    if ((cs & 3) == 3) {
        static int r3dbg = 0;
        uint32_t ss = (uint32_t)(g_exc_frame[6] & 0xFFFF);
        if (r3dbg < 4 || ss != 0x1B) {
            r3dbg++;
            exc_puts("  IRQ from ring3 vec="); exc_puthex(vector);
            exc_puts(" rip=0x"); exc_puthex(eip);
            exc_puts(" cs=0x"); exc_puthex(cs);
            exc_puts(" ss=0x"); exc_puthex(ss);
            exc_puts(" rsp=0x"); exc_puthex64(g_exc_frame[5]);
            exc_puts("\r\n");
        }
    }
    if (vector >= IRQ0_VEC && vector <= IRQ15_VEC) {
        uint8_t irq = (uint8_t)(vector - IRQ0_VEC);
        trace_point(TRACE_IRQ, sched_current_pid(), vector, 0);
        if (g_irq_handlers[irq]) g_irq_handlers[irq]();
        pic_send_eoi(irq);
    } else if (vector < 32) {
        // K2-T4: NMI 记录现场并继续; 超阈值转 panic
        if (vector == 2) {
            nmi_frame_t nf;
            nf.vector = vector;
            nf.rip = g_exc_frame[2];
            nf.cs = g_exc_frame[3];
            nf.rsp = g_exc_frame[5];
            const uint8_t* sp = (const uint8_t*)(uintptr_t)nf.rsp;
            for (int i = 0; i < 64; i++) nf.stack_top[i] = sp ? sp[i] : 0xCC;
            nmi_note(&nf);
            if (nmi_count() > nmi_threshold()) kpanic("nmi");
            return;
        }
        // K1-T3: 内核栈守卫页命中 -> 终止当前任务, 内核继续
        if (vector == 14 && mm_guard_hit(g_exc_cr2)) {
            syslog(SYSLOG_ERROR, "fault: stack guard hit pid=%d rip=0x%x cr2=0x%x",
                   sched_current_pid(), (unsigned)eip, (unsigned)g_exc_cr2);
            if (sched_kill_current()) return;
        }
        // ---- 故障隔离 (故障容错支柱) ----
        // CS 的 RPL (bit0-1) == 3 表示异常发生在 ring3 用户态。
        // 用户进程的非法访问/非法指令只应终止该进程, 绝不能让内核停机:
        // 记审计日志 -> 置当前进程 DEAD -> 由随后的 sched_tick_isr 切走。
        if ((cs & 3) == 3) {
            trace_point(TRACE_EXC, sched_current_pid(), vector, eip);
            syslog(SYSLOG_ERROR, "fault: ring3 exception #%d pid=%d rip=0x%x cr2=0x%x -> kill process",
                   (int)vector, sched_current_pid(), (unsigned)eip, (unsigned)g_exc_cr2);
            // 串口诊断 (COM1): 便于无窗口环境下定位用户态崩溃
            exc_puts("*** RING3 FAULT #");
            exc_puthex(vector);
            exc_puts(" pid=");
            exc_puthex((uint32_t)sched_current_pid());
            exc_puts(" rip=0x");
            exc_puthex(eip);
            exc_puts(" cs=0x");
            exc_puthex(cs);
            exc_puts(" cr2=0x");
            exc_puthex64(g_exc_cr2);
            exc_puts("\r\n    frame(hex): vec=");
            exc_puthex64(g_exc_frame[0]);
            exc_puts(" err=");
            exc_puthex64(g_exc_frame[1]);
            exc_puts(" rip=");
            exc_puthex64(g_exc_frame[2]);
            exc_puts(" cs=");
            exc_puthex64(g_exc_frame[3]);
            exc_puts(" rfl=");
            exc_puthex64(g_exc_frame[4]);
            exc_puts(" rsp=");
            exc_puthex64(g_exc_frame[5]);
            exc_puts(" ss=");
            exc_puthex64(g_exc_frame[6]);
            exc_puts("\r\n    gpr: rax=");
            exc_puthex64(g_exc_gpr[14]);
            exc_puts(" rcx=");
            exc_puthex64(g_exc_gpr[13]);
            exc_puts(" rdx=");
            exc_puthex64(g_exc_gpr[12]);
            exc_puts(" rdi=");
            exc_puthex64(g_exc_gpr[8]);
            exc_puts(" rsi=");
            exc_puthex64(g_exc_gpr[9]);
            exc_puts(" r8=");
            exc_puthex64(g_exc_gpr[7]);
            exc_puts(" r9=");
            exc_puthex64(g_exc_gpr[6]);
            // 故障指令处的字节 (辅助判断是否落在数据/填充字节上)
            exc_puts("\r\n    mem[rip]:        ");
            exc_putbytes((const uint8_t*)(uintptr_t)g_exc_frame[2], 8);
            exc_puts("\r\n    pf_err: ");
            exc_puts((g_exc_frame[1] & 1) ? "PROT" : "NOTPRESENT");
            exc_puts((g_exc_frame[1] & 2) ? " WRITE" : " READ");
            exc_puts((g_exc_frame[1] & 4) ? " USER" : " KERNEL");
            exc_puts((g_exc_frame[1] & 16) ? " IFETCH" : " DATA");
            exc_puts("\r\n");
            // 诊断: 故障指令页与 CR2 页的映射标志 (0xFFFFFFFF = 未映射)
            {
                uint64_t f1 = 0, f2 = 0, f3 = 0;
                int64_t p1 = paging_query(g_exc_frame[2] & ~0xFFFULL, &f1);
                int64_t p2 = paging_query(g_exc_cr2 & ~0xFFFULL, &f2);
                int64_t p3 = paging_query(0x20020000ULL, &f3);
                exc_puts("    rip_page  pa=0x");
                exc_puthex((uint32_t)p1);
                exc_puts(" fl=0x");
                exc_puthex((uint32_t)f1);
                exc_puts("\r\n    cr2_page  pa=0x");
                exc_puthex((uint32_t)p2);
                exc_puts(" fl=0x");
                exc_puthex((uint32_t)f2);
                exc_puts("\r\n    code_page pa=0x");
                exc_puthex((uint32_t)p3);
                exc_puts(" fl=0x");
                exc_puthex((uint32_t)f3);
                exc_puts("\r\n");
            }
            if (sched_kill_current())
                return;   // 内核保持存活, 调度器将切换到其他线程
            syslog(SYSLOG_ERROR, "fault: no other runnable thread -> halt");
        }
        // ring0 异常: 内核状态不可信, 打印寄存器现场并停机, 避免静默后无限重执行
        // K4-T3: 保守软恢复 —— 仅 ring0 #PF 且 CR2 在用户地址区, 同类未达 3 次时
        // 终止当前任务并继续; 其余情况保持原停机路径。
        if ((cs & 3) != 3 && vector == 14) {
            recover_class_t rc = recover_classify((uint32_t)vector,
                                                  g_exc_cr2, g_exc_frame[5]);
            if (rc == RECOVER_KILL_TASK) {
                recover_note((uint32_t)vector);
                if (recover_count((uint32_t)vector) < RECOVER_MAX_STRIKES) {
                    syslog(SYSLOG_ERROR,
                           "fault: recoverable #PF pid=%d cr2=0x%x -> kill task",
                           sched_current_pid(), (unsigned)g_exc_cr2);
                    if (sched_kill_current()) return;
                }
            }
        }
        exception_dump(vector, eip, cs, eflags);
        for (;;) { __asm__ volatile("cli; hlt"); }
    }
}

static const char* const EXC_NAMES[32] = {
    "divide error", "debug", "NMI", "breakpoint",
    "overflow", "BOUND", "invalid opcode", "device not available",
    "double fault", "coprocessor overrun", "invalid TSS", "segment not present",
    "stack-segment fault", "general protection", "page fault", "reserved",
    "x87 FPU error", "alignment check", "machine check", "SIMD exception",
    "virtualization", "control-protection", "reserved", "reserved",
    "reserved", "reserved", "reserved", "reserved",
    "reserved", "reserved", "reserved", "reserved"
};

static void exc_putc(char c) {
    serial_debug_putc(c);
}
static void exc_puts(const char* s) {
    for (; *s; ++s) exc_putc(*s);
}
static void exc_puthex(uint32_t v) {
    const char* d = "0123456789ABCDEF";
    exc_putc('0'); exc_putc('x');
    for (int i = 28; i >= 0; i -= 4) exc_putc(d[(v >> i) & 0xF]);
}

// 由 idt_asm.asm 的 isr_common 填充: #PF 故障线性地址
uint64_t g_exc_cr2 = 0;
// 由 idt_asm.asm 的 isr_common 填充: 完整中断帧 (ring3 故障诊断用)
uint64_t g_exc_frame[7] = {0};
uint64_t g_exc_gpr[15] = {0};
uint64_t g_iret_dbg[5] = {0};    // iretq 目标帧捕获: [rip, cs, rflags, rsp, ss]

static void exc_puthex64(uint64_t v) {
    const char* d = "0123456789ABCDEF";
    exc_putc('0'); exc_putc('x');
    for (int i = 60; i >= 0; i -= 4) exc_putc(d[(v >> i) & 0xF]);
}
// 以十六进制转储 n 个字节 (用于核对用户代码在内存中的真实内容)
static void exc_putbytes(const uint8_t* p, int n) {
    const char* d = "0123456789ABCDEF";
    for (int i = 0; i < n; i++) {
        exc_putc(d[(p[i] >> 4) & 0xF]);
        exc_putc(d[p[i] & 0xF]);
        exc_putc(' ');
    }
}

// 异常现场打印 (串口 + VGA 屏幕), 然后停机
static void exception_dump(uint32_t vector, uint32_t eip, uint32_t cs, uint32_t eflags) {
    extern void vga_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg);
    extern void vga_fill_rect(int x0, int y0, int x1, int y1, uint8_t c);
    extern void vga_clear(uint8_t color);
    const char* name = (vector < 32) ? EXC_NAMES[vector] : "exception";

    // 串口
    exc_puts("*** EXCEPTION #");
    exc_puthex(vector);
    exc_puts(": ");
    exc_puts(name);
    exc_puts(" at eip=");
    exc_puthex(eip);
    exc_puts(" cs=");
    exc_puthex(cs);
    exc_puts(" eflags=");
    exc_puthex(eflags);
    exc_puts(" cr2=");
    exc_puthex64(g_exc_cr2);
    exc_puts("\r\n");
    // iretq 目标帧 (isr_common 在 iretq 前捕获): 失败返回的 [RIP,CS,RFLAGS,RSP,SS]
    exc_puts("    iret target: rip="); exc_puthex64(g_iret_dbg[0]);
    exc_puts(" cs="); exc_puthex64(g_iret_dbg[1]);
    exc_puts(" rfl="); exc_puthex64(g_iret_dbg[2]);
    exc_puts(" rsp="); exc_puthex64(g_iret_dbg[3]);
    exc_puts(" ss="); exc_puthex64(g_iret_dbg[4]);
    exc_puts("\r\n");
    // #GP 自身的中断帧 (ring0): [vector,err,rip,cs,rflags]
    exc_puts("    exc frame: vec="); exc_puthex64(g_exc_frame[0]);
    exc_puts(" err="); exc_puthex64(g_exc_frame[1]);
    exc_puts(" rip="); exc_puthex64(g_exc_frame[2]);
    exc_puts(" cs="); exc_puthex64(g_exc_frame[3]);
    exc_puts(" rfl="); exc_puthex64(g_exc_frame[4]);
    exc_puts(" rsp_lo="); exc_puthex64(g_exc_frame[5]);
    exc_puts("\r\n");

    // iretq 目标帧 (isr_common 在每条 iretq 前捕获): #GP-on-iretq 时用它定位损坏的返回帧。
    // 关键判据: rip/cs/ss 是否为 0 (未初始化的栈) 或非规范值 (陈旧/已释放的栈)。
    exc_puts("    iret frame: rip=");
    exc_puthex64(g_iret_dbg[0]);
    exc_puts(" cs=");
    exc_puthex64(g_iret_dbg[1]);
    exc_puts(" rfl=");
    exc_puthex64(g_iret_dbg[2]);
    exc_puts(" rsp=");
    exc_puthex64(g_iret_dbg[3]);
    exc_puts(" ss=");
    exc_puthex64(g_iret_dbg[4]);
    exc_puts("\r\n");

    // 本次异常的中断帧 + 通用寄存器 (ring0 异常没有 RSP/SS 两个槽, 该两项无效)
    exc_puts("    frame: vec=");
    exc_puthex64(g_exc_frame[0]);
    exc_puts(" err=");
    exc_puthex64(g_exc_frame[1]);
    exc_puts(" rip=");
    exc_puthex64(g_exc_frame[2]);
    exc_puts(" cs=");
    exc_puthex64(g_exc_frame[3]);
    exc_puts(" rfl=");
    exc_puthex64(g_exc_frame[4]);
    exc_puts(" rsp=");
    exc_puthex64(g_exc_frame[5]);
    exc_puts(" ss=");
    exc_puthex64(g_exc_frame[6]);
    exc_puts("\r\n    gpr:");
    {
        static const char* gn[15] = {"r15","r14","r13","r12","r11","r10","r9","r8",
                                     "rdi","rsi","rbp","rbx","rdx","rcx","rax"};
        for (int i = 0; i < 15; i++) {
            exc_puts(" "); exc_puts(gn[i]); exc_puts("="); exc_puthex64(g_exc_gpr[i]);
        }
    }
    exc_puts("\r\n");
    // 线程表: 对照 sav= (saved_rsp) 找出 iret 用了谁的帧
    sched_dump_threads();

    // VGA 屏幕
    vga_clear(0);   // 黑底
    vga_fill_rect(0, 0, 319, 199, 1);  // 深蓝背景
    vga_draw_text(20, 40, "KERNEL EXCEPTION", 15, 1);
    vga_draw_text(20, 60, name, 10, 1);           // 绿色异常名
    char buf[32];
    buf[0] = '#'; buf[1] = '0' + (vector / 10) % 10; buf[2] = '0' + (vector % 10); buf[3] = '\0';
    vga_draw_text(20, 76, buf, 15, 1);
    char eipbuf[16];
    eipbuf[0] = 'E'; eipbuf[1] = 'I'; eipbuf[2] = 'P'; eipbuf[3] = ':'; eipbuf[4] = '\0';
    vga_draw_text(20, 92, eipbuf, 15, 1);
    const char* hexd = "0123456789ABCDEF";
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++) buf[9 - i] = hexd[(eip >> (4 * i)) & 0xF];
    buf[10] = '\0';
    vga_draw_text(52, 92, buf, 15, 1);
    vga_draw_text(20, 120, "System halted.", 15, 1);
    (void)eflags;
}

// PIT 定时器中断：每 tick 1ms
void pit_handler(void) {
    g_ticks++;
    // UEFI 下屏幕只由 GOP 帧缓冲驱动: 周期把 0xA0000 前端镜像上屏
    // (内部有 ~40ms 节流; BIOS 路径无 GOP 信息时自动失效)
    gfx_gop_present();
    // 阶段 2: 通知调度器检查是否需要切换线程
    sched_request();
}

void pit_init(uint32_t hz) {
    g_ticks = 0;
    uint32_t divisor = PIT_FREQUENCY / hz;
    outb(PIT_CMD, 0x36);  // 通道 0，读写低/高字节，模式 3
    outb(PIT_CH0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));

    irq_register(0, pit_handler);
    irq_enable(0);
}

uint32_t get_ticks(void) {
    return g_ticks;
}

// ---- 空闲 / CPU 利用率统计 ----
uint64_t g_idle_ticks = 0;

uint64_t get_idle_ticks(void) {
    return g_idle_ticks;
}

// 低功耗空闲一拍: 开中断后 hlt, 唤醒后计入空闲统计。
// 前台应用延迟循环里用它代替忙等, 使空闲时间正确计入 CPU 利用率分母。
void cpu_idle_halt(void) {
    __asm__ volatile("sti; hlt");
    g_idle_ticks++;
}

void sleep_ms(uint32_t ms) {
    uint32_t end = g_ticks + ms;
    while (g_ticks < end) {
        __asm__ volatile("sti; hlt");
    }
}

// sched.c - 抢占式内核线程调度器实现 (阶段 2)
#include "sched.h"
#include "cpu.h"
#include "linux.h"
#include "kheap.h"
#include "gdt.h"
#include "pmm.h"
#include "paging.h"
#include "diag_perf.h"   // 独立页表 (阶段 4)
#include "diag_trace.h"  // K1-T4 跟踪点
#include "mm_guard.h"    // K1-T3 内核栈守卫页
#include "irq_wq.h"      // K2-T6 延迟工作队列
#include "watchdog.h"    // K4-T2 停滞检测
#include "syscall.h"  // syscall_set_kernel_rsp (阶段 4)
#include "io.h"       // inb/outb (static inline)
#include "idt.h"      // get_ticks (阻塞睡眠到期判定)
#include <stdint.h>
#include <stddef.h>

extern char stack_top[];   // start.asm 的内核栈顶 (主线程)

#define MAX_THREADS    16
#define KSTACK_SIZE    (16 * 1024)      // 16 KB 内核栈
#define QUANTUM_TICKS  5                // 5 ms 时间片 (PIT 1000Hz)

static pcb_t   g_threads[MAX_THREADS];

static int     g_thread_count = 0;
static int     g_next_pid = 1;

#define STARVE_WINDOW_MS 2000
#define STARVE_RING      32

static sched_starve_evt_t g_starve[STARVE_RING];
static int      g_starve_head;
static int      g_starve_count;
static uint32_t g_longest_wait;
static uint64_t g_sleep_req_total;
static uint64_t g_sleep_err_total;
static pcb_t*  g_current = NULL;
static int     g_sched_inited = 0;

// ---- 用户 TLS 基址 (IA32_FS_BASE) ----
#define MSR_FS_BASE 0xC0000100
static uint64_t msr_read(uint32_t msr) {
    uint32_t lo, hi; __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}
static void msr_write(uint32_t msr, uint64_t val) {
    __asm__ volatile("wrmsr" :: "c"(msr), "a"((uint32_t)val), "d"((uint32_t)(val >> 32)));
}
uint64_t sched_get_fs_base(void) { return msr_read(MSR_FS_BASE); }
void sched_set_fs_base(uint64_t base) {
    msr_write(MSR_FS_BASE, base);
    if (g_current) g_current->fs_base = base;
}
void sched_set_fs_base_of(int pid, uint64_t base) {
    for (int i = 0; i < g_thread_count; i++)
        if (g_threads[i].pid == pid) g_threads[i].fs_base = base;
}

// ---- 程序断点 / 用户堆 (SYS_BRK) ----
uint64_t sched_get_brk(void) { return g_current ? g_current->brk : 0; }
void sched_set_brk(uint64_t brk) { if (g_current) g_current->brk = brk; }
static uint64_t g_kernel_cr3;
static volatile int g_sched_pending = 0;   // pit_handler 设, sched_tick_isr 清

// ---- 串口输出 (测试线程用, 不依赖 kernel.c 的 static 函数) ----
static void s_putc(char c) {
    for (unsigned i = 0; i < 0x2000; ++i) {
        if (inb(0x3FD) & 0x20) { outb(0x3F8, (uint8_t)c); return; }
    }
}
static void s_puts(const char* s) { for (; *s; ++s) s_putc(*s); }
static void s_hex(uint64_t v) {
    const char* d = "0123456789ABCDEF";
    s_puts("0x");
    for (int i = 60; i >= 0; i -= 4) s_putc(d[(v >> i) & 0xF]);
}
static void s_putd(int n) {
    char buf[12]; int i = 0;
    if (n < 0) { s_putc('-'); n = -n; }
    if (n == 0) { s_putc('0'); return; }
    while (n > 0) { buf[i++] = '0' + (n % 10); n /= 10; }
    while (i > 0) s_putc(buf[--i]);
}

static sched_release_observer_t g_release_obs;
static uint64_t g_release_count;

void sched_set_release_observer(sched_release_observer_t obs) { g_release_obs = obs; }
uint64_t sched_release_count(void) { return g_release_count; }
void sched_reset_release_count(void) { g_release_count = 0; }

/* Each published PCB owns one reference, including a dead thread that has
 * not left its stack yet. Dropping the last reference releases the tables.
 * MAX_THREADS is small, so scanning avoids a second ownership registry. */
static void release_address_space_locked(uint64_t pml4) {
    if (!pml4 || pml4 == g_kernel_cr3) return;
    for (int i = 0; i < g_thread_count; i++)
        if (g_threads[i].pml4_phys == pml4) return;
    paging_destroy(pml4);
    g_release_count++;                       // P0B.3: 可观测性 — 释放计数
    if (g_release_obs) g_release_obs(pml4);  // P0B.3: 释放观测回调
}

/* Reap only after execution has moved to another stack/address space. */
static void reap_locked(void) {
    for (int i = 1; i < g_thread_count; i++) {
        pcb_t* p = &g_threads[i];
        if (p == g_current || p->state != TS_DEAD) continue;
        perf_task_clear(p->pid);
        if (p->is_linux) linux_ctx_free(p->pid);
        uint64_t pml4 = p->pml4_phys;
        p->pml4_phys = 0;
        release_address_space_locked(pml4);
        if (p->guard_va) {
            mm_guard_release(p->guard_va);
            p->guard_va = 0;
            p->guard_size = 0;
        }
        if (p->kstack_raw) {
            kfree((void*)(uintptr_t)p->kstack_raw);
            p->kstack_raw = 0;
            p->kstack_base = 0;
        }
        // 栈已释放: 立刻丢弃指向它的栈帧指针, 否则陈旧 saved_rsp 一旦被切回就会
        // iret 到已回收(可能被清零)的内存 -> 整机 #GP (VMware 直接关闭虚拟 CPU)。
        p->saved_rsp = 0;
    }
}

void sched_reap(void) {
    uint64_t flags = irq_save();
    reap_locked();
    irq_restore(flags);
}

static pcb_t* available_slot(void) {
    if (!g_sched_inited || g_next_pid == 0x7fffffff) return NULL;
    reap_locked();
    for (int i = 1; i < g_thread_count; i++) {
        if (&g_threads[i] != g_current && g_threads[i].state == TS_DEAD)
            return &g_threads[i];
    }
    return g_thread_count < MAX_THREADS ? &g_threads[g_thread_count] : NULL;
}

static void publish_slot(pcb_t* p) {
    if (p == &g_threads[g_thread_count]) ++g_thread_count;
    p->pid = g_next_pid++;
    p->tgid = p->pid;          // P0B.1: 默认每个 PCB 自成一个线程组
    p->state = TS_READY;
    perf_task_init(p->pid);
}

static void thread_trampoline(void) {
    g_current->thread_entry();
    sched_exit();
}

// ============================================================
// 初始化: 当前执行流成为 PID 0 (主线程)
// ============================================================
void sched_init(void) {
    if (g_sched_inited) return;
    g_sched_inited = 1;
    g_kernel_cr3 = paging_get_cr3();

    pcb_t* p = &g_threads[0];
    p->pid = 0;
    p->name[0]='m'; p->name[1]='a'; p->name[2]='i'; p->name[3]='n';
    p->name[4]=0;
    p->state = TS_RUNNING;
    p->kstack_base = NULL;       // 主线程用 start.asm 的 64KB BSS 栈
    p->kstack_size = 0;
    p->saved_rsp = 0;            // 首次中断时由 sched_tick_isr 填入
    p->kernel_rsp0 = (uint64_t)(uintptr_t)stack_top;  // 主线程用 start.asm 栈
    p->is_user = 0;
    p->is_thread = 0;
    p->tgid = 0;                 // P0B.1: 主线程组 tgid=0, 不参与 exit_group 误杀
    p->futex_addr = 0;
    p->quantum = QUANTUM_TICKS;

    perf_task_init(0);
    g_thread_count = 1;
    g_current = p;
    s_puts("[sched] init: main thread pid=0\r\n");
}

// ============================================================
// 创建内核线程: 分配栈, 伪造中断栈帧
// ============================================================
static void install_guard(pcb_t* p, uintptr_t stack_base) {
    p->guard_va = 0;
    p->guard_size = 0;
    /* K3-T1 起 CR0.WP=1: 守卫页位于内核堆块内部, 堆元数据写只读页会 #PF。
     * 守卫页与当前堆布局不兼容, 默认关闭并登记降级; 重新设计为独立栈帧后再启用。 */
    {
        static int warned;
        if (!warned) {
            warned = 1;
            s_puts("[degrade] feature=guard reason=wp-conflict\r\n");
        }
    }
    (void)stack_base;
    return;

    uint64_t gva = 0;
    if (mm_guard_install((uint64_t)stack_base, KSTACK_SIZE, &gva) == 0) {
        p->guard_va = gva;
        p->guard_size = 4096;
    } else {
        static int warned;
        if (!warned) {
            warned = 1;
            s_puts("[degrade] feature=guard reason=nomem\r\n");
        }
    }
}

static int create_thread_locked(void (*entry)(void), const char* name) {
    pcb_t* p = available_slot();
    if (!p || !entry) return -1;

    void* kstack = kmalloc(KSTACK_SIZE + 8192 + 16);
    if (!kstack) return -1;

    // 栈基址 4KB 对齐: 下沿留一页守卫页 (K1-T3)
    uintptr_t kstack_base = ((uintptr_t)kstack + 16 + 4096 + 0xFFF) & ~(uintptr_t)0xFFF;
    uintptr_t kstack_top = kstack_base + KSTACK_SIZE;
    kstack_top &= ~((uintptr_t)15);

    // 从栈顶往下伪造中断栈帧 (与 isr_common 的 pop 顺序匹配)
    // 栈帧: [r15..rax(15), vector, dummy, RIP, CS, RFLAGS, RSP, SS]
    uintptr_t initial_rsp = kstack_top - 40; // return slot + MS x64 shadow, RSP%16=8
    uint64_t* sp = (uint64_t*)initial_rsp;
    sp--; *sp = GDT_KERNEL_DS;            // SS  (0x10, ring0 数据段)
    sp--; *sp = (uint64_t)initial_rsp;     // RSP (iretq 后线程栈顶)
    sp--; *sp = 0x202;                     // RFLAGS (IF=1, 允许抢占)
    sp--; *sp = GDT_KERNEL_CS;            // CS  (0x08, ring0 代码段)
    sp--; *sp = (uint64_t)(uintptr_t)thread_trampoline; // RIP
    sp--; *sp = 0;                         // dummy error code
    sp--; *sp = 32;                        // vector (IRQ0, 仅占位)
    for (int i = 0; i < 15; i++) { sp--; *sp = 0; }  // r15..rax = 0


    p->kstack_base = (void*)kstack_base;
    p->kstack_size = KSTACK_SIZE;
    p->kstack_raw = (uint64_t)(uintptr_t)kstack;
    install_guard(p, kstack_base);
    p->saved_rsp = (uint64_t)(uintptr_t)sp;
    p->kernel_rsp0 = (uint64_t)kstack_top;   // 内核线程的 TSS.rsp0
    p->is_user = 0;
    p->is_linux = 0;
    p->pml4_phys = 0;
    p->entry = 0;
    p->user_rsp = 0;
    p->fs_base = 0;
    p->brk = 0;
    // 槽位可能复用自已回收线程: 这些字段不随 publish_slot 重置, 必须显式清掉,
    // 否则会继承上一个主人的 is_thread (页表回收语义错误) 与 futex_addr (睡眠不醒)。
    p->is_thread = 0;
    p->futex_addr = 0;
    p->guard_va = 0;
    p->guard_size = 0;
    p->wait_since_tick = get_ticks();
    p->last_run_tick = 0;
    p->switch_in_count = 0;
    p->sleep_req_ms = 0;
    p->cpu_ticks = 0;
    p->thread_entry = entry;
    p->state = TS_READY;
    p->quantum = QUANTUM_TICKS;
    // 复制名字
    int j; for (j = 0; j < 15 && name && name[j]; j++) p->name[j] = name[j];
    p->name[j] = 0;

    publish_slot(p);
    s_puts("[sched] created thread pid=");
    s_putd(p->pid);
    s_puts(" name=");
    s_puts(p->name);
    s_puts("\r\n");
    return p->pid;
}

int sched_create_thread(void (*entry)(void), const char* name) {
    uint64_t flags = irq_save();
    int pid = create_thread_locked(entry, name);
    irq_restore(flags);
    return pid;
}

// ============================================================
// 创建用户态进程 (ring3): 独立内核栈 + 用户态中断栈帧
// ============================================================
int sched_create_user_process(uint64_t entry, uint64_t user_rsp, const char* name) {
    if (!paging_is_user(entry) || user_rsp < USER_SPACE_START + 0x4000 ||
        user_rsp > USER_SPACE_END || (user_rsp & 0xFFF)) return -1;
    uint64_t irq_flags = irq_save();
    uint64_t old_cr3 = paging_get_cr3();
    uint64_t pml4 = paging_clone_kernel();
    int pid = -1;
    if (pml4) {
        paging_switch(pml4);
        int ok = 1;
        for (int i = 1; i <= 4; i++) {
            uint64_t pa = pmm_alloc_frame();
            if (!pa || paging_map_4k(user_rsp - i * 0x1000, pa, PG_USER | PG_RW | PG_OWNED | PG_NX)) {
                if (pa) pmm_free_frame(pa);
                ok = 0;
                break;
            }
        }
        paging_switch(old_cr3);
        if (ok) pid = sched_create_user_process_ex(pml4, entry, user_rsp, name, 0);
        if (pid < 0) paging_destroy(pml4);
    }
    irq_restore(irq_flags);
    return pid;
}

static int create_user_locked(uint64_t pml4, uint64_t entry, uint64_t user_rsp,
                              const char* name, int is_linux) {
    pcb_t* p = available_slot();
    if (!p || !pml4 || (pml4 & 0xFFF) || !paging_is_user(entry) ||
        user_rsp <= USER_SPACE_START || user_rsp > USER_SPACE_END) return -1;

    void* kstack = kmalloc(KSTACK_SIZE + 8192 + 16);
    if (!kstack) return -1;

    uintptr_t kstack_base = ((uintptr_t)kstack + 16 + 4096 + 0xFFF) & ~(uintptr_t)0xFFF;
    uintptr_t kstack_top = kstack_base + KSTACK_SIZE;
    kstack_top &= ~((uintptr_t)15);

    // 伪造用户态中断栈帧 (CS=0x23 ring3 代码, SS=0x1B ring3 数据)
    uint64_t* sp = (uint64_t*)kstack_top;
    sp--; *sp = GDT_USER_DS | 3;            // SS = 0x1B (用户数据段 ring3)
    sp--; *sp = user_rsp;                    // RSP = 用户栈顶
    sp--; *sp = 0x202;                        // RFLAGS (IF=1)
    sp--; *sp = GDT_USER_CS | 3;            // CS = 0x23 (用户代码段 ring3)
    sp--; *sp = entry;                        // RIP = ELF 入口
    sp--; *sp = 0;                            // dummy error code
    sp--; *sp = 32;                           // vector (IRQ0, 占位)
    for (int i = 0; i < 15; i++) { sp--; *sp = 0; }  // r15..rax = 0


    p->kstack_base = (void*)kstack_base;
    p->kstack_size = KSTACK_SIZE;
    p->kstack_raw = (uint64_t)(uintptr_t)kstack;
    install_guard(p, kstack_base);
    p->saved_rsp = (uint64_t)(uintptr_t)sp;
    p->kernel_rsp0 = (uint64_t)kstack_top;   // 用户进程的独立内核栈顶
    p->is_user = 1;
    p->is_linux = is_linux;
    p->state = TS_READY;
    p->quantum = QUANTUM_TICKS;
    p->pml4_phys = pml4;                    // 调用方提供的独立页表
    p->entry = entry;                       // 记录入口 (SYS_SPAWN 用)
    p->user_rsp = user_rsp;                 // 记录用户栈顶 (SYS_SPAWN 用)
    p->fs_base = 0;                         // 用户 TLS 基址 (arch_prctl 设置)
    p->brk = 0;                             // 用户堆顶: 首次 SYS_BRK 时初始化为 USER_HEAP_BASE
    // 复用槽位时清掉上一个主人的遗留标记 (process 默认不是线程; 线程由
    // sched_create_user_thread 创建后置 is_thread=1)。
    p->is_thread = 0;
    p->futex_addr = 0;
    p->guard_va = 0;
    p->guard_size = 0;
    p->wait_since_tick = get_ticks();
    p->last_run_tick = 0;
    p->switch_in_count = 0;
    p->sleep_req_ms = 0;
    p->cpu_ticks = 0;
    int j; for (j = 0; j < 15 && name && name[j]; j++) p->name[j] = name[j];
    p->name[j] = 0;

    publish_slot(p);
    s_puts("[sched] created user process pid=");
    s_putd(p->pid);
    s_puts(" name=");
    s_puts(p->name);
    s_puts(" entry=");
    s_putd((int)entry);

    s_puts("\r\n");
    return p->pid;
}
int sched_create_user_process_ex(uint64_t pml4, uint64_t entry, uint64_t user_rsp,
                                 const char* name, int is_linux) {
    uint64_t flags = irq_save();
    int pid = create_user_locked(pml4, entry, user_rsp, name, is_linux);
    irq_restore(flags);
    return pid;
}
// 标记当前线程终止, 永久挂起
// ============================================================
void sched_exit(void) {
    (void)irq_save();
    if (g_current) {
        g_current->state = TS_DEAD;
        s_puts("[sched] thread pid=");
        s_putd(g_current->pid);
        s_puts(" exited\r\n");
    }
    // 开中断并永久 hlt: 下个 tick 调度器选走别的线程, 不再选回 DEAD
    for (;;) { __asm__ volatile("sti; hlt"); }
}

int sched_mark_group_dead(int tgid) {
    if (tgid <= 0) return 0;      // 主线程组不参与, 防止误杀 GUI
    int n = 0;
    for (int i = 0; i < g_thread_count; i++) {
        if (g_threads[i].tgid == tgid && g_threads[i].state != TS_DEAD) {
            g_threads[i].state = TS_DEAD;
            n++;
        }
    }
    return n;
}

// P0B.2: 线程组退出 — 同 tgid 全部置 DEAD, 永久挂起。
// tgid<=0 时退化为单线程退出, 避免误杀主线程组 (pid 0)。
void sched_exit_group(void) {
    (void)irq_save();
    if (g_current) {
        int tgid = g_current->tgid;
        if (tgid > 0) sched_mark_group_dead(tgid);
        else g_current->state = TS_DEAD;
        s_puts("[sched] thread group tgid=");
        s_putd(tgid);
        s_puts(" exited\r\n");
    }
    for (;;) { __asm__ volatile("sti; hlt"); }
}

int sched_current_tgid(void) {
    return g_current ? g_current->tgid : -1;
}

// ============================================================
// pit_handler 调用: 标记需要调度检查
// ============================================================
void sched_request(void) {
    g_sched_pending = 1;
}

// ============================================================
// 故障隔离: 终止当前线程(进程), 由中断返回路径完成切换
// 说明: 只标记 DEAD + 置调度挂起, 不在此处切换栈 (当前正运行在它的
//       内核栈上)。isr_common 随后调用 sched_tick_isr, 因 cur 已 DEAD
//       而选下一个线程并返回其栈帧, 从而安全离开。真正回收 (栈/页表)
//       延迟到 reap_locked(): 它跳过 g_current, 故不会释放正在使用的栈。
// ============================================================
int sched_kill_current(void) {
    if (!g_sched_inited || !g_current) return 0;
    if (g_current->pid == 0) return 0;          // 主线程 (GUI) 不可被隔离终止
    int has_other = 0;
    for (int i = 0; i < g_thread_count; i++) {
        if (&g_threads[i] != g_current && g_threads[i].state != TS_DEAD) { has_other = 1; break; }
    }
    if (!has_other) return 0;                   // 无其他可运行线程: 交调用方停机
    g_current->state = TS_DEAD;
    g_sched_pending = 1;                        // 使紧跟其后的 sched_tick_isr 立即切换
    s_puts("[sched] killed pid=");
    s_putd(g_current->pid);
    s_puts(" (fault isolation)\r\n");
    return 1;
}

// ============================================================
// 选下一个 非 DEAD 且 非 SLEEP 线程 (轮转)
// ============================================================
static pcb_t* pick_next(void) {
    if (g_thread_count <= 1) return g_current;
    int start = (int)(g_current - g_threads);
    for (int i = 1; i < g_thread_count; i++) {
        int idx = (start + i) % g_thread_count;
        if (g_threads[idx].state != TS_DEAD && g_threads[idx].state != TS_SLEEP)
            return &g_threads[idx];
    }
    return g_current;  // 全不可运行就留在当前
}

// ============================================================
// iret 栈帧健全性校验 (防御: 帧损坏 = 整机挂死)
// ------------------------------------------------------------
// isr_common 切栈后直接 pop 15 个通用寄存器 + iretq。若 saved_rsp 指向被踩坏、
// 已回收或从未初始化的内存, iretq 会加载到非法 RIP/CS/RFLAGS —— 在 ring0 变成
// 不可恢复的 #GP, 连异常处理器都只能停机 (VMware 表现为"虚拟 CPU 进入关闭状态")。
// 现在改成: 切换前校验帧, 不合格的线程直接隔离 (DEAD), 并留下串口告警。
// 判据:
//   1) saved_rsp 落在该线程自己的内核栈内 (主线程用 start.asm 的 64KB 启动栈);
//   2) 帧空间完整 (15 GPR + vector + err + RIP/CS/RFLAGS 至少 20 个槽);
//   3) RFLAGS.bit1 必须为 1 (架构恒定; 全零/未初始化栈帧在此暴露);
//   4) CS 必须是内核段或用户段;
//   5) RIP 非 0。
// ============================================================
static int frame_ok(const pcb_t* p) {
    uint64_t lo, hi;
    if (p->kstack_base) {
        lo = (uint64_t)(uintptr_t)p->kstack_base;
        hi = lo + p->kstack_size;
    } else if (p->pid == 0) {
        lo = (uint64_t)(uintptr_t)stack_top - 65536ULL;   // start.asm 启动栈
        hi = (uint64_t)(uintptr_t)stack_top;
    } else {
        return 0;
    }
    uint64_t s = p->saved_rsp;
    if (s < lo + 20 * 8 || s + 20 * 8 > hi) return 0;
    uint64_t* f = (uint64_t*)s;
    if ((f[19] & 2ULL) == 0) return 0;                   // RFLAGS.bit1 恒 1
    uint64_t cs = f[18] & ~3ULL;
    if (cs != GDT_KERNEL_CS && cs != GDT_USER_CS) return 0;
    if (f[17] == 0) return 0;                            // RIP
    return 1;
}

// 选下一个线程并校验其 iret 帧; 帧损坏的线程就地隔离, 换下一个。
static pcb_t* pick_next_checked(void) {
    for (int tries = 0; tries < MAX_THREADS; tries++) {
        pcb_t* n = pick_next();
        if (n == g_current) return n;
        if (frame_ok(n)) return n;
        s_puts("[sched] WARN: bad iret frame pid=");
        s_putd(n->pid);
        s_puts(" sav=");
        s_hex(n->saved_rsp);
        s_puts(" rfl=");
        s_hex(n->saved_rsp ? ((uint64_t*)(uintptr_t)n->saved_rsp)[19] : 0);
        s_puts(" cs=");
        s_hex(n->saved_rsp ? ((uint64_t*)(uintptr_t)n->saved_rsp)[18] : 0);
        s_puts(" -> isolated\r\n");
        n->state = TS_DEAD;      // 帧已损坏: 隔离, 其栈/页表交给 reap 回收
    }
    return g_current;
}

// 阻塞睡眠: 当前线程让出 CPU 直到约 ms 毫秒后由调度器唤醒。
void sched_sleep(uint32_t ms) {
    pcb_t* cur = g_current;
    if (!cur || cur->pid == 0) return;        // 主线程(GUI, pid 0) 不让步睡眠
    if (ms == 0) ms = 1;
    cur->state = TS_SLEEP;
    cur->wake_tick = get_ticks() + ms;
    cur->sleep_req_ms = ms;
    cur->wait_since_tick = 0;
    g_sched_pending = 1;                       // 触发下一次调度立即让出
}

// ============================================================
// isr_common 调用: 调度核心
// ============================================================
uint64_t sched_tick_isr(uint64_t cur_rsp) {
    wq_drain_budget(4);          // K2-T6: tick 尾部有界 drain
    wd_tick(get_ticks());        // K4-T2: 5s 停滞 -> #1 重启 / #2 停机
    if (!g_sched_inited || !g_sched_pending) return 0;
    g_sched_pending = 0;
    reap_locked();

    // 唤醒到期的睡眠者 (每 tick 检查; 调度本就每 tick 触发)
    uint32_t now = get_ticks();
    for (int i = 0;i < g_thread_count;i++) {
        pcb_t* t = &g_threads[i];
        if (t->state == TS_SLEEP && t->futex_addr == 0 &&
            (int32_t)(now - t->wake_tick) >= 0) {
            if (t->sleep_req_ms) {
                g_sleep_req_total += t->sleep_req_ms;
                g_sleep_err_total += (uint32_t)(int32_t)(now - t->wake_tick);
            }
            t->sleep_req_ms = 0;
            t->state = TS_READY;
            t->wait_since_tick = now;
        }
    }

    // K1-T5: 2s 窗口未获 CPU 的可运行任务 -> 事件 + 下次权重提升
    int runnable = 0;
    for (int i = 1; i < g_thread_count; i++) {
        pcb_t* t = &g_threads[i];
        if (t->state != TS_READY) continue;
        runnable++;
        if (!t->wait_since_tick) t->wait_since_tick = now;
        uint32_t waited = now - t->wait_since_tick;
        if (waited < STARVE_WINDOW_MS) continue;
        sched_starve_evt_t evt;
        evt.pid = t->pid;
        evt.wait_ms = waited;
        evt.runnable = (uint32_t)runnable;
        if (g_starve_count < STARVE_RING) {
            g_starve[(g_starve_head + g_starve_count) % STARVE_RING] = evt;
            g_starve_count++;
        } else {
            g_starve[g_starve_head] = evt;
            g_starve_head = (g_starve_head + 1) % STARVE_RING;
        }
        if (waited > g_longest_wait) g_longest_wait = waited;
        if (t->quantum < 255) t->quantum++;
        t->wait_since_tick = now;
    }

    pcb_t* cur = g_current;
    if (cur) {
        cur->cpu_ticks++;
        cur->last_run_tick = now;
        cur->wait_since_tick = 0;
    }
    perf_account(cur->pid, cur->is_user ? PERF_UTIME : PERF_STIME, 1);
    cur->saved_rsp = cur_rsp;          // 保存当前栈帧

    if (cur->state == TS_DEAD || cur->state == TS_SLEEP) {
        // 当前已死或睡眠: 立即切走
        pcb_t* next = pick_next_checked();

        if (next == cur) {
            if (cur->state == TS_SLEEP) cur->state = TS_READY;  // 无人可切, 醒来继续
            return 0;
        }
        perf_account(next->pid, PERF_SWITCHES, 1);
        perf_account(next->pid, PERF_SWITCHES, 1);
        next->switch_in_count++;
        next->last_run_tick = now;
        next->wait_since_tick = 0;
        trace_point(TRACE_SCHED, next->pid, cur_rsp, next->saved_rsp);
    g_current = next;
        next->state = TS_RUNNING;
        next->quantum = QUANTUM_TICKS;
        gdt_set_rsp0(next->kernel_rsp0);  // 切 TSS.rsp0 到新线程的内核栈
        syscall_set_kernel_rsp(next->kernel_rsp0);  // 切 syscall 栈 (阶段 4)
        msr_write(MSR_FS_BASE, next->fs_base);      // 切用户 TLS 基址
        paging_switch(next->pml4_phys ? next->pml4_phys : g_kernel_cr3);  // 切页表 (阶段 4)
        return next->saved_rsp;
    }

    if (--cur->quantum > 0) return 0;  // 时间片未用完

    pcb_t* next = pick_next_checked();
    if (next == cur) {
        cur->quantum = QUANTUM_TICKS;   // 只有自己, 续命
        return 0;
    }
    cur->state = TS_READY;
    next->state = TS_RUNNING;
    next->quantum = QUANTUM_TICKS;
    next->switch_in_count++;
    next->last_run_tick = now;
    next->wait_since_tick = 0;
    trace_point(TRACE_SCHED, next->pid, cur_rsp, next->saved_rsp);
    g_current = next;

    gdt_set_rsp0(next->kernel_rsp0);      // 切 TSS.rsp0 到新线程的内核栈
    syscall_set_kernel_rsp(next->kernel_rsp0);  // 切 syscall 栈 (阶段 4)
    msr_write(MSR_FS_BASE, next->fs_base);      // 切用户 TLS 基址
    paging_switch(next->pml4_phys ? next->pml4_phys : g_kernel_cr3);  // 切页表 (阶段 4)
    return next->saved_rsp;
}

int sched_set_fork_state(int pid, const uint64_t* top) {
    if (!top) return -1;
    uint64_t irq=irq_save();
    int result=-1;
    for (int i=1;i<g_thread_count;i++) {
        pcb_t* p=&g_threads[i];
        if (p->pid!=pid || p->state!=TS_READY || !p->is_user || !p->saved_rsp) continue;
        uint64_t* f=(uint64_t*)(uintptr_t)p->saved_rsp;
        // idt_asm frame: r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rbx,rdx,rcx,rax.
        f[0]=top[-9]; f[1]=top[-8]; f[2]=top[-7]; f[3]=top[-6];
        f[4]=top[-2]; f[5]=top[-12]; f[6]=top[-10]; f[7]=top[-11];
        f[8]=top[-15]; f[9]=top[-14]; f[10]=top[-5]; f[11]=top[-4];
        f[12]=top[-13]; f[13]=top[-3]; f[14]=0;
        // Keep the new child's selected stack, CS/SS and sanitized flags.
        result=0; break;
    }
    irq_restore(irq);
    return result;
}

int sched_current_pid(void) {
    return g_current ? g_current->pid : -1;
}

// 致命异常时的线程表转储 (一次性输出): 用于定位损坏/陈旧/未初始化的 saved_rsp。
// 输出顺序与 g_threads[] 一致, 便于和崩溃现场的 iret 帧对照。
void sched_dump_threads(void) {
    s_puts("[sched] threads:");
    for (int i = 0; i < g_thread_count; i++) {
        pcb_t* p = &g_threads[i];
        s_puts(" pid="); s_putd(p->pid);
        s_puts(" st=");  s_putd(p->state);
        s_puts(" sav="); s_hex(p->saved_rsp);
        s_puts(" kstk="); s_hex((uint64_t)(uintptr_t)p->kstack_base);
        s_puts(" krsp0="); s_hex(p->kernel_rsp0);
        s_puts(" us=");  s_putd(p->is_user);
        s_puts(" th=");  s_putd(p->is_thread);
        s_puts(" q=");   s_putd(p->quantum);
    }
    s_puts("\r\n");
}

int sched_current_is_linux(void) {
    return g_current ? g_current->is_linux : 0;
}

int sched_thread_count(void) {
    int count = 0;
    for (int i = 0; i < g_thread_count; i++)
        if (g_threads[i].state != TS_DEAD) ++count;
    return count;
}

int sched_is_dead(int pid) {
    for (int i = 0; i < g_thread_count; i++)
        if (g_threads[i].pid == pid) return g_threads[i].state == TS_DEAD;
    return 1;
}

int sched_terminate(int pid) {
    uint64_t flags=irq_save();
    int result=0;
    for (int i=1;i<g_thread_count;i++) {
        pcb_t* p=&g_threads[i];
        if (p->pid==pid && p!=g_current && p->state!=TS_DEAD) {
            p->state=TS_DEAD; g_sched_pending=1; result=1; break;
        }
    }
    irq_restore(flags);
    return result;
}

int sched_oom_select(int* out_pid, uint64_t* out_bytes) {
    uint64_t flags = irq_save();
    int best_pid = -1;
    uint64_t best = 0;
    for (int i = 1; i < g_thread_count; i++) {
        pcb_t* p = &g_threads[i];
        if (p->state == TS_DEAD || !p->is_user || p->pid <= 0) continue;
        if (!p->pml4_phys) continue;
        uint64_t bytes = paging_user_bytes(p->pml4_phys);
        if (bytes > best) {
            best = bytes;
            best_pid = p->pid;
        }
    }
    irq_restore(flags);
    if (best_pid < 0) return 0;
    if (out_pid) *out_pid = best_pid;
    if (out_bytes) *out_bytes = best;
    return 1;
}

int sched_starve_drain(sched_starve_evt_t* out, int max) {
    uint64_t flags = irq_save();
    int n = 0;
    while (n < max && g_starve_count > 0) {
        if (out) out[n] = g_starve[g_starve_head];
        g_starve_head = (g_starve_head + 1) % STARVE_RING;
        g_starve_count--;
        n++;
    }
    irq_restore(flags);
    return n;
}

int sched_starve_pending(void) { return g_starve_count; }

uint32_t sched_longest_wait_ms(void) { return g_longest_wait; }

int sched_sleep_drift(uint32_t* permille) {
    if (!permille || !g_sleep_req_total) return -1;
    *permille = (uint32_t)((g_sleep_err_total * 1000) / g_sleep_req_total);
    return 0;
}

uint64_t sched_current_entry(void) {
    return g_current ? g_current->entry : 0;
}

void sched_replace_current_image(uint64_t pml4, uint64_t entry, uint64_t user_rsp) {
    if (!g_current) return;
    uint64_t flags = irq_save();
    uint64_t old = g_current->pml4_phys;
    g_current->pml4_phys = pml4;
    g_current->entry = entry;
    g_current->user_rsp = user_rsp;
    release_address_space_locked(old);
    irq_restore(flags);
}

uint64_t sched_current_user_rsp(void) {
    return g_current ? g_current->user_rsp : 0;
}

// 当前进程的页表物理地址 (clone CLONE_VM 共享父进程地址空间)
uint64_t sched_current_pml4(void) {
    return g_current ? g_current->pml4_phys : 0;
}

// 创建用户态线程: 共享调用方提供的页表 (不复制), 标记 is_thread=1
int sched_create_user_thread(uint64_t pml4, uint64_t entry, uint64_t user_rsp,
                             const char* name) {
    uint64_t flags = irq_save();
    int parent_tgid = g_current ? g_current->tgid : 0;
    int pid = create_user_locked(pml4, entry, user_rsp, name, 1);
    if (pid >= 0) {
        for (int i = 0; i < g_thread_count; i++)
            if (g_threads[i].pid == pid) {
                g_threads[i].is_thread = 1;
                g_threads[i].tgid = parent_tgid;   // P0B.1: 线程归属父进程线程组
                break;
            }
    }
    irq_restore(flags);
    return pid;
}

// futex 等待: 当前线程阻塞在 addr 上, 直到 sched_futex_wake 唤醒
void sched_futex_wait(uint64_t addr) {
    if (!g_current || g_current->pid == 0) return;
    g_current->futex_addr = addr;
    g_current->state = TS_SLEEP;
    g_current->wake_tick = 0xFFFFFFFF;
    g_sched_pending = 1;
}

// futex 唤醒: 唤醒最多 max 个等待在 addr 上的线程
int sched_futex_wake(uint64_t addr, int max) {
    int count = 0;
    for (int i = 0; i < g_thread_count && count < max; i++) {
        pcb_t* t = &g_threads[i];
        if (t->state == TS_SLEEP && t->futex_addr == addr) {
            t->futex_addr = 0;
            t->state = TS_READY;
            count++;
        }
    }
    return count;
}

// ============================================================
// 测试线程: 往串口输出, 验证多线程切换
// ============================================================
static void test_thread_a(void) {
    for (int n = 0; n < 8; n++) {
        s_puts("[A#");
        s_putd(sched_current_pid());
        s_puts("] tick ");
        s_putd(n);
        s_puts("\r\n");
        for (volatile int i = 0; i < 3000000; i++);
    }
    sched_exit();
}

static void test_thread_b(void) {
    for (int n = 0; n < 8; n++) {
        s_puts("[B#");
        s_putd(sched_current_pid());
        s_puts("] tick ");
        s_putd(n);
        s_puts("\r\n");
        for (volatile int i = 0; i < 3000000; i++);
    }
    sched_exit();
}

// 创建测试线程 (kernel.c 在 app_run 前调用)
void sched_run_test(void) {
    sched_create_thread(test_thread_a, "testA");
    sched_create_thread(test_thread_b, "testB");
    s_puts("[sched] test threads created, scheduler running\r\n");
}

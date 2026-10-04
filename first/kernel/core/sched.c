// sched.c - 抢占式内核线程调度器实现 (阶段 2)
#include "sched.h"
#include "cpu.h"
#include "linux.h"
#include "kheap.h"
#include "gdt.h"
#include "pmm.h"
#include "paging.h"   // 独立页表 (阶段 4)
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
static void s_putd(int n) {
    char buf[12]; int i = 0;
    if (n < 0) { s_putc('-'); n = -n; }
    if (n == 0) { s_putc('0'); return; }
    while (n > 0) { buf[i++] = '0' + (n % 10); n /= 10; }
    while (i > 0) s_putc(buf[--i]);
}

/* Reap only after execution has moved to another stack/address space. */
static void reap_locked(void) {
    for (int i = 1; i < g_thread_count; i++) {
        pcb_t* p = &g_threads[i];
        if (p == g_current || p->state != TS_DEAD) continue;
        if (p->is_linux) linux_ctx_free(p->pid);
        if (p->pml4_phys) { paging_destroy(p->pml4_phys); p->pml4_phys = 0; }
        if (p->kstack_base) { kfree(p->kstack_base); p->kstack_base = 0; }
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
    p->state = TS_READY;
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
    p->quantum = QUANTUM_TICKS;

    g_thread_count = 1;
    g_current = p;
    s_puts("[sched] init: main thread pid=0\r\n");
}

// ============================================================
// 创建内核线程: 分配栈, 伪造中断栈帧
// ============================================================
static int create_thread_locked(void (*entry)(void), const char* name) {
    pcb_t* p = available_slot();
    if (!p || !entry) return -1;

    void* kstack = kmalloc(KSTACK_SIZE);
    if (!kstack) return -1;

    // 栈顶 16 字节对齐 (C ABI 要求)
    uintptr_t kstack_top = (uintptr_t)kstack + KSTACK_SIZE;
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


    p->kstack_base = kstack;
    p->kstack_size = KSTACK_SIZE;
    p->saved_rsp = (uint64_t)(uintptr_t)sp;
    p->kernel_rsp0 = (uint64_t)kstack_top;   // 内核线程的 TSS.rsp0
    p->is_user = 0;
    p->is_linux = 0;
    p->pml4_phys = 0;
    p->entry = 0;
    p->user_rsp = 0;
    p->fs_base = 0;
    p->brk = 0;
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
            if (!pa || paging_map_4k(user_rsp - i * 0x1000, pa, PG_USER | PG_RW | PG_OWNED)) {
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

    void* kstack = kmalloc(KSTACK_SIZE);
    if (!kstack) return -1;

    uintptr_t kstack_top = (uintptr_t)kstack + KSTACK_SIZE;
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


    p->kstack_base = kstack;
    p->kstack_size = KSTACK_SIZE;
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

// 阻塞睡眠: 当前线程让出 CPU 直到约 ms 毫秒后由调度器唤醒。
void sched_sleep(uint32_t ms) {
    pcb_t* cur = g_current;
    if (!cur || cur->pid == 0) return;        // 主线程(GUI, pid 0) 不让步睡眠
    if (ms == 0) ms = 1;
    cur->state = TS_SLEEP;
    cur->wake_tick = get_ticks() + ms;
    g_sched_pending = 1;                       // 触发下一次调度立即让出
}

// ============================================================
// isr_common 调用: 调度核心
// ============================================================
uint64_t sched_tick_isr(uint64_t cur_rsp) {
    if (!g_sched_inited || !g_sched_pending) return 0;
    g_sched_pending = 0;
    reap_locked();

    // 唤醒到期的睡眠者 (每 tick 检查; 调度本就每 tick 触发)
    uint32_t now = get_ticks();
    for (int i = 0;i < g_thread_count;i++) {
        pcb_t* t = &g_threads[i];
        if (t->state == TS_SLEEP && (int32_t)(now - t->wake_tick) >= 0)
            t->state = TS_READY;
    }

    pcb_t* cur = g_current;
    cur->saved_rsp = cur_rsp;          // 保存当前栈帧

    if (cur->state == TS_DEAD || cur->state == TS_SLEEP) {
        // 当前已死或睡眠: 立即切走
        pcb_t* next = pick_next();

        if (next == cur) {
            if (cur->state == TS_SLEEP) cur->state = TS_READY;  // 无人可切, 醒来继续
            return 0;
        }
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

    pcb_t* next = pick_next();
    if (next == cur) {
        cur->quantum = QUANTUM_TICKS;   // 只有自己, 续命
        return 0;
    }
    cur->state = TS_READY;
    next->state = TS_RUNNING;
    next->quantum = QUANTUM_TICKS;
    g_current = next;

    gdt_set_rsp0(next->kernel_rsp0);      // 切 TSS.rsp0 到新线程的内核栈
    syscall_set_kernel_rsp(next->kernel_rsp0);  // 切 syscall 栈 (阶段 4)
    msr_write(MSR_FS_BASE, next->fs_base);      // 切用户 TLS 基址
    paging_switch(next->pml4_phys ? next->pml4_phys : g_kernel_cr3);  // 切页表 (阶段 4)
    return next->saved_rsp;
}

int sched_current_pid(void) {
    return g_current ? g_current->pid : -1;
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

uint64_t sched_current_entry(void) {
    return g_current ? g_current->entry : 0;
}

void sched_replace_current_image(uint64_t pml4, uint64_t entry, uint64_t user_rsp) {
    if (!g_current) return;
    g_current->pml4_phys = pml4;
    g_current->entry = entry;
    g_current->user_rsp = user_rsp;
}

uint64_t sched_current_user_rsp(void) {
    return g_current ? g_current->user_rsp : 0;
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
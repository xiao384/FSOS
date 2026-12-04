// sched.h - 抢占式内核线程调度器 (阶段 2)
//
// 时钟中断 (IRQ0, 1000Hz) 驱动轮转调度。在 isr_common 的 idt_dispatch
// 返回后调用 sched_tick_isr: 保存当前栈帧指针到 PCB, 选下一个 READY 线程,
// 返回其 saved_rsp; isr_common 把它加载到 rsp 后 pop + iretq 即完成切换。
//
// 线程创建时在内核栈上伪造一个中断栈帧 (RIP=entry, CS=内核段, RFLAGS=IF=1),
// 首次切换到它时 iretq "返回"到线程入口。
#ifndef SCHED_H
#define SCHED_H

#include <stdint.h>

// 线程状态
typedef enum {
    TS_READY,      // 可运行
    TS_RUNNING,    // 正在 CPU 上
    TS_SLEEP,      // 阻塞睡眠 (sched_sleep; 到期由 sched_tick_isr 唤醒)
    TS_DEAD        // 已终止 (调度器跳过)
} thread_state_t;

// 进程控制块
typedef struct pcb {
    void           (*thread_entry)(void);
    int            pid;
    char           name[16];
    thread_state_t state;
    void*          kstack_base;   // 4KB 对齐的栈基址 (NULL=主线程用 start.asm 栈)
    uint32_t       kstack_size;   // 栈大小
    uint64_t       kstack_raw;    // kmalloc 原始指针 (K1-T3 守卫页 padding 前)
    uint64_t       saved_rsp;     // 中断栈帧指针 (isr_common 的 rsp, 切换锚点)
    uint64_t       kernel_rsp0;   // TSS.rsp0 (用户态中断进入内核的栈顶)
    int            is_user;       // 1=用户态进程(ring3), 0=内核线程(ring0)
    int            is_linux;      // 1=Linux 兼容进程 (syscall 转发到 linux_syscall)
    int            quantum;       // 剩余时间片 (tick 数)
    uint32_t       wake_tick;     // TS_SLEEP 到期时刻 (ms, get_ticks())
    uint64_t       pml4_phys;     // 用户进程独立页表 PML4 物理地址 (0=用初始页表)
    uint64_t       entry;         // 用户进程入口 (SYS_SPAWN 用)
    uint64_t       user_rsp;      // 用户栈顶 (SYS_SPAWN 分配独立栈)
    uint64_t       fs_base;       // 用户 TLS 基址 (IA32_FS_BASE, arch_prctl 设置)
    uint64_t       brk;           // 程序断点/用户堆顶 (SYS_BRK; 0 = 未初始化)
int            is_thread;     // 1=共享地址空间线程; 最后一个 PCB 释放页表
    int            tgid;          // 线程组 ID (主进程 = 自身 pid; 线程 = 父进程 tgid)
    uint64_t       futex_addr;    // futex 等待地址 (0=不在等待; !=0 时 tick 不按超时唤醒)
    uint64_t       guard_va;      // K1-T3 内核栈守卫页 VA (0=未安装)
    uint32_t       guard_size;    // K1-T3 守卫页字节数
    uint32_t       wait_since_tick;   // K1-T5 进入 READY 的时刻 (0=运行中)
    uint32_t       last_run_tick;     // K1-T5 最近一次运行 tick
    uint32_t       switch_in_count;   // K1-T5 切入次数
    uint32_t       sleep_req_ms;      // K1-T5 本次睡眠请求毫秒
    uint64_t       cpu_ticks;         // K1-T5 累计 CPU tick
} pcb_t;

// 初始化调度器: 当前执行流成为 PID 0 (主线程/GUI), 开抢占
void sched_init(void);

// 创建内核线程: entry 为入口 (不返回; 内部应调 sched_exit 或死循环)
// 返回 pid, -1 失败
int  sched_create_thread(void (*entry)(void), const char* name);

// 创建用户态进程 (ring3): entry = 用户虚拟地址, user_rsp = 用户栈顶
// 分配独立内核栈, 伪造用户态中断栈帧 (CS=0x23, SS=0x1B)
// 返回 pid, -1 失败
int  sched_create_user_process(uint64_t entry, uint64_t user_rsp, const char* name);

// 同上, 但使用调用方已建好的页表 pml4, 并标记 is_linux (Linux 兼容进程)
// 返回 pid, -1 失败
int  sched_create_user_process_ex(uint64_t pml4, uint64_t entry, uint64_t user_rsp,
                                  const char* name, int is_linux);

// 标记当前线程终止, 永久挂起让出 CPU (不返回)
void sched_exit(void) __attribute__((noreturn));

// P0B.2: 线程组退出 — 把同 tgid 的全部线程置 DEAD, 永久挂起 (不返回)。
// 与 sched_exit 的区别: sched_exit 只结束当前线程, 主线程退出后 worker 仍存活
// 会继续使用共享地址空间; 本函数保证整组结束 (FR-A03-5/6, Q4)。
void sched_exit_group(void) __attribute__((noreturn));

// 当前线程的 tgid (无当前线程返回 -1)
int  sched_current_tgid(void);

// P0B.2: 把同 tgid 的线程全部置 DEAD, 返回被标记数量 (不挂起, 供测试/内核复用)。
// tgid<=0 (主线程组) 不参与, 防止误杀 GUI。
int  sched_mark_group_dead(int tgid);

// P0B.3: 地址空间释放观测回调 — 最后一个使用者释放页表时触发一次 (可观测性 P4)。
typedef void (*sched_release_observer_t)(uint64_t pml4);
void     sched_set_release_observer(sched_release_observer_t obs);
uint64_t sched_release_count(void);
void     sched_reset_release_count(void);

// pit_handler 调用: 标记本次 tick 需要调度检查
void sched_request(void);
void sched_reap(void);

// 故障隔离: 终止"当前"线程(进程), 并把调度权交还中断返回路径。
// 仅当存在其他可运行线程时返回 1 (此时随后的 sched_tick_isr 会立即切换走);
// 若当前是最后可运行的线程或主线程(pid 0), 返回 0, 调用方应转入内核停机流程。
// 供 ring3 用户态异常处理使用: 用户进程崩溃不应拖垮内核。
int  sched_kill_current(void);

// 阻塞睡眠: 当前线程 (ring3 进程) 让出 CPU 直到约 ms 毫秒后由调度器唤醒。
// 降低忙等 CPU 占用 (替代用户态自旋延迟)。主线程(GUI, pid 0)不睡眠。
void sched_sleep(uint32_t ms);

// isr_common 调用: cur_rsp = 当前中断栈帧指针
// 返回新栈帧指针 (需切换), 0 = 不切换
uint64_t sched_tick_isr(uint64_t cur_rsp);

// 调试: 当前线程 pid
int  sched_current_pid(void);

// 当前线程是否为 Linux 兼容进程 (syscall 分发用)
int  sched_current_is_linux(void);

// 调试: 线程数
int  sched_thread_count(void);

// 检查指定 pid 是否已终止 (阶段 4: SYS_WAIT)
int  sched_is_dead(int pid);

// 获取当前进程的 entry (阶段 4: SYS_SPAWN)
uint64_t sched_current_entry(void);

// 获取当前进程的用户栈顶 (阶段 4: SYS_SPAWN)
uint64_t sched_current_user_rsp(void);

// 替换当前进程的映像 (阶段3: Linux execve) —— 更新页表/入口/栈, 供后续切换使用
// Caller must switch CR3 to pml4 first; releases the old image's PCB reference.
void sched_replace_current_image(uint64_t pml4, uint64_t entry, uint64_t user_rsp);
// Terminate an inactive non-kernel task; reclamation is deferred to reap.
int sched_terminate(int pid);

// K1-T2 OOM 候选: 最大 RSS 的 ring3 进程 (pid!=0, is_user=1, 非 DEAD)。
// 返回 1 并回填 pid/rss；无候选返回 0。
int sched_oom_select(int* out_pid, uint64_t* out_bytes);

// K1-T5 饥饿事件 (2s 窗口未获 CPU 的可运行任务)
typedef struct {
    int      pid;
    uint32_t wait_ms;
    uint32_t runnable;
} sched_starve_evt_t;

int      sched_starve_drain(sched_starve_evt_t* out, int max);
int      sched_starve_pending(void);
uint32_t sched_longest_wait_ms(void);
int      sched_sleep_drift(uint32_t* permille);

// 用户 TLS 基址 (IA32_FS_BASE) 读写 —— Linux arch_prctl(ARCH_SET_FS/ARCH_GET_FS)
uint64_t sched_get_fs_base(void);
void     sched_set_fs_base(uint64_t base);
void     sched_set_fs_base_of(int pid, uint64_t base);
// Copy a saved syscall entry frame into a new child's iret frame (child RAX=0).
int      sched_set_fork_state(int pid, const uint64_t* syscall_stack_top);

// 程序断点/用户堆顶 (SYS_BRK): 0 表示未初始化 (内核返回 USER_HEAP_BASE)
uint64_t sched_get_brk(void);
void     sched_set_brk(uint64_t brk);

// 创建用户态线程 (ring3): 共享调用方提供的页表 pml4 (不复制), is_linux=1, is_thread=1
// 用于 Linux clone(CLONE_VM) 线程语义; reap 时不 destroy pml4 (父进程拥有)
int  sched_create_user_thread(uint64_t pml4, uint64_t entry, uint64_t user_rsp,
                              const char* name);

// 当前进程的页表物理地址 (clone CLONE_VM 用来共享父进程地址空间)
uint64_t sched_current_pml4(void);

// futex 等待: 当前线程阻塞在 addr 上 (TS_SLEEP, tick 不唤醒), 直到 sched_futex_wake
void sched_futex_wait(uint64_t addr);

// futex 唤醒: 唤醒最多 max 个等待在 addr 上的线程, 返回实际唤醒数
int  sched_futex_wake(uint64_t addr, int max);

// 创建 2 个测试线程验证多线程切换 (kernel.c 调用)
void sched_run_test(void);

// 致命异常时的线程表转储 (每次一行/线程; 仅异常停机路径调用)
void sched_dump_threads(void);

#endif // SCHED_H

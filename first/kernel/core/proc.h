// proc.h - 进程注册表 (任务管理器展示用的"逻辑进程"模型)
//
// 注意: FSOS 已具备真正的抢占式调度器 (见 sched.c: PIT 时钟 + 上下文切换,
// 支持内核线程与 ring3 用户进程, 包括 Linuxulator 的 is_linux 进程)。
// 本文件不是调度器, 而是一张供任务管理器展示用的"逻辑进程"表: 把
// "系统必要进程 / 系统非必要进程 / 程序进程"三类以 proc_t 呈现,
// 与 sched.c 的 pcb_t 是两套独立数据结构。
// 程序进程 (PROC_PROGRAM) 拥有真实的内核堆缓冲, 结束时通过 kfree 释放,
// 内存占用 (kheap_used) 会真实下降, 使"结束进程"可见。
//
// 数据诚实性 (2026-09 修订):
//   * mem_kb: 程序进程行 = 真实 kmalloc 缓冲大小; "kernel" 行 = 实测 kheap_used;
//     其余静态服务行的数字是标称估算值 (这些服务没有独立内存记账)。
//   * cpu_permille / cpu_time_ms: 内核没有 per-process CPU 记账。cpu_permille 是
//     proc_tick 用 get_ticks/get_idle_ticks 实测的【系统整体】占用率 (同一时刻所有
//     存活行相同), cpu_time_ms 是该行处于 RUNNING 的累计墙上时间。两者都不是
//     单进程 CPU 测量值, 界面上不要把 cpu_permille 当作"该进程占用"。
#ifndef PROC_H
#define PROC_H

#include <stdint.h>

typedef enum {
    PROC_SYS_NECESSARY,  // 系统必要进程 (不可结束)
    PROC_SYS_OPTIONAL,   // 系统非必要进程 (可结束)
    PROC_PROGRAM         // 用户/程序进程 (可结束, 拥有内核堆缓冲)
} proc_type_t;

typedef enum {
    PROC_RUNNING,
    PROC_SUSPENDED,
    PROC_TERMINATED
} proc_state_t;

typedef struct {
    int         pid;
    const char* name;
    const char* desc;
    proc_type_t type;
    proc_state_t state;
    uint32_t    mem_kb;        // 内存占用 (KB): 程序进程为真实缓冲; 静态行为标称估算; kernel 行为实测堆占用
    int         cpu_permille;  // CPU 占用 (千分之一) —— 实测的【系统整体】占用率, 非 per-process
    uint64_t    cpu_time_ms;   // 该行处于 RUNNING 的累计墙上时间 (ms), 非 CPU 时间
    int         killable;      // 1=可结束 (系统必要进程为 0)
    void*       owned;         // 程序进程拥有的内核堆缓冲 (结束即释放)
    uint32_t    owned_size;    // owned 缓冲字节数
} proc_t;

// 初始化进程表 (内含程序进程的内核堆分配)
void   proc_init(void);
int    proc_count(void);
proc_t* proc_get(int i);
// 结束进程: 0=成功, -1=系统必要不可结束, -2=已结束/挂起无效
int    proc_kill(int i);
// 恢复进程: 仅"挂起"态能恢复为运行态 (返回 0); 已终止的进程内存已释放,
// 无法复活, 返回 -2 (不再伪造重新分配)
int    proc_resume(int i);
// 每个采样周期推进一次: 用实测系统占用刷新 cpu_permille, 按采样间隔累计 cpu_time_ms
void   proc_tick(uint32_t dt_ms);

const char* proc_type_str(proc_type_t t);
const char* proc_state_str(proc_state_t s);

// 动态添加程序进程 (语言运行时按需启动时调用, 体现"空闲不占用"):
// 分配内核堆缓冲(内存统计真实上升), 返回进程表索引 i (供 proc_kill 释放), -1 失败
int proc_add(const char* name, const char* desc, uint32_t mem_kb);

#endif // PROC_H

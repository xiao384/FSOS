// proc.c - 进程注册表实现 (展示用的"逻辑进程"表, 不是调度器; 见 proc.h)
#include "proc.h"
#include "kheap.h"
#include "idt.h"     // get_ticks / get_idle_ticks (实测系统 CPU 占用)
#include <stdint.h>

#define PROC_MAX 24

static proc_t g_procs[PROC_MAX];
static int    g_count = 0;
static int    g_inited = 0;

static void add_proc(int pid, const char* name, const char* desc,
                     proc_type_t t, uint32_t mem_kb, int killable) {
    if (g_count >= PROC_MAX) return;
    proc_t* p = &g_procs[g_count++];
    p->pid = pid;
    p->name = name;
    p->desc = desc;
    p->type = t;
    p->state = PROC_RUNNING;
    p->mem_kb = mem_kb;
    // CPU 字段不在这里编造: 旧的 LCG 伪随机初值已删除; proc_tick 用真实计数器
    // (get_ticks/get_idle_ticks) 刷新 cpu_permille, 并累计 cpu_time_ms。
    p->cpu_permille = 0;
    p->cpu_time_ms = 0;
    p->killable = killable;
    p->owned = NULL;
    p->owned_size = 0;
}

void proc_init(void) {
    if (g_inited) return;
    g_inited = 1;
    g_count = 0;

    // ---- 系统必要进程 (不可结束) ----
    // 注: 这些"内核服务"没有独立的内存记账, 下面的 mem_kb 是标称估算值
    // (程序进程行的 mem_kb 则来自真实的 kmalloc 缓冲大小, 见文件末尾的分配)。
    add_proc(1,  "kernel",  "内核核心 (调度/内存/中断)", PROC_SYS_NECESSARY, 1024, 0);
    // "kernel" 行改为显示【实测】内核堆占用 (kheap_used), 不再写死 1024KB
    g_procs[0].mem_kb = (uint32_t)(kheap_used() / 1024u);
    add_proc(2,  "idt",     "中断与异常分发",           PROC_SYS_NECESSARY, 32,   0);
    add_proc(3,  "pit",     "系统定时器 1000Hz",        PROC_SYS_NECESSARY, 8,    0);
    add_proc(4,  "vga",     "显示驱动 (VGA/VBE)",       PROC_SYS_NECESSARY, 64,   0);
    add_proc(5,  "kb",      "键盘驱动",                 PROC_SYS_NECESSARY, 16,   0);
    add_proc(6,  "mouse",   "鼠标驱动",                 PROC_SYS_NECESSARY, 24,   0);
    add_proc(7,  "ata",     "磁盘驱动",                 PROC_SYS_NECESSARY, 128,  0);
    add_proc(8,  "wm",      "窗口管理器",               PROC_SYS_NECESSARY, 256,  0);
    // 注: python 运行时改为按需启动(见 lang.c), 不在启动时常驻, 空闲不占内存。

    // ---- 系统非必要进程 (可结束) ----
    add_proc(10, "logind",  "登录服务",                 PROC_SYS_OPTIONAL, 64,   1);
    add_proc(11, "usrmgrd", "用户管理服务",             PROC_SYS_OPTIONAL, 96,   1);
    add_proc(12, "termd",   "终端守护进程",             PROC_SYS_OPTIONAL, 48,   1);

    // ---- 程序进程 (可结束, 拥有真实内核堆缓冲) ----
    // 分配内核堆缓冲, 结束时 kfree 释放, 内存条会真实下降
    struct { int pid; const char* name; const char* desc; uint32_t kb; } prog[] = {
        { 13, "terminal", "终端程序",        256 },
        { 14, "desktop",  "图形桌面程序",    512 },
        { 15, "usrapp",   "用户管理程序",    128 },
        { 16, "taskmgr",  "任务管理器 (本程序)", 128 },
    };
    for (unsigned i = 0; i < sizeof(prog) / sizeof(prog[0]); i++) {
        add_proc(prog[i].pid, prog[i].name, prog[i].desc, PROC_PROGRAM, prog[i].kb, 1);
        // 在进程表末尾找到刚加入的项, 分配其专属缓冲
        proc_t* p = &g_procs[g_count - 1];
        uint32_t bytes = prog[i].kb * 1024u;
        p->owned = kmalloc(bytes);
        p->owned_size = p->owned ? bytes : 0;
        if (!p->owned) p->mem_kb = 0;
    }
}

int proc_count(void) { return g_count; }
proc_t* proc_get(int i) {
    if (i < 0 || i >= g_count) return NULL;
    return &g_procs[i];
}

int proc_kill(int i) {
    proc_t* p = proc_get(i);
    if (!p) return -2;
    if (!p->killable) return -1;                 // 系统必要进程, 不可结束
    if (p->state != PROC_RUNNING) return -2;     // 已结束/挂起
    // 释放程序进程拥有的内核堆缓冲 (真实内存回收)
    if (p->owned) {
        kfree(p->owned);
        p->owned = NULL;
        p->owned_size = 0;
        p->mem_kb = 0;
    }
    p->state = PROC_TERMINATED;
    p->cpu_permille = 0;
    return 0;
}

// 动态添加程序进程 (语言运行时按需启动时调用).
// 分配内核堆缓冲使内存统计真实上升; 返回进程表索引 (供 proc_kill 释放), -1 失败.
int proc_add(const char* name, const char* desc, uint32_t mem_kb) {
    if (g_count >= PROC_MAX) return -1;
    int pid = 100 + g_count;   // 与静态 pid 区分
    add_proc(pid, name, desc, PROC_PROGRAM, mem_kb, 1);
    proc_t* p = &g_procs[g_count - 1];
    uint32_t bytes = mem_kb * 1024u;
    p->owned = kmalloc(bytes);
    p->owned_size = p->owned ? bytes : 0;
    if (!p->owned) p->mem_kb = 0;
    p->state = PROC_RUNNING;
    return g_count - 1;        // 索引
}

int proc_resume(int i) {
    proc_t* p = proc_get(i);
    if (!p) return -2;
    if (!p->killable) return -1;
    if (p->state == PROC_RUNNING) return 0;
    // 已结束 (PROC_TERMINATED) 的程序进程, 其内核堆缓冲已被 proc_kill 释放,
    // 无法凭空复原 —— 旧实现硬编码 kmalloc(128KB) 伪造出内存占用, 现已删除,
    // 这里如实返回 -2 (不能恢复)。只有"挂起"态可以真正恢复为运行态。
    if (p->state == PROC_TERMINATED) return -2;
    p->state = PROC_RUNNING;
    return 0;
}

// 采样周期: 只用真实计数器更新, 不再做伪随机游走。
//   cpu_permille: 实测的【系统整体】CPU 占用率 (千分之一) = 1 - 空闲 tick/总 tick
//     (g_idle_ticks 由 idt.h 的 cpu_idle_halt/kb_wait 累加)。内核没有 per-process
//     CPU 记账, 因此同一时刻所有存活行显示同一数值 —— 它是"系统占用"而不是
//     "该进程占用", 字段语义见 proc.h 的逐条说明。
//   cpu_time_ms: 该行处于 PROC_RUNNING 的累计墙上时间 (按调用方给的采样间隔计),
//     不是 CPU 时间。
//   "kernel" 行的 mem_kb: 实测内核堆占用 (kheap_used)。
static uint32_t s_last_ticks = 0;
static uint32_t s_last_idle  = 0;

void proc_tick(uint32_t dt_ms) {
    uint32_t t = get_ticks();
    uint32_t idle = (uint32_t)get_idle_ticks();
    int cpu = 0;
    if (s_last_ticks != 0) {
        uint32_t dt = t - s_last_ticks;          // uint32 差值: 天然处理回绕
        uint32_t di = idle - s_last_idle;
        if (di > dt) di = dt;                    // 防御: 空闲不可能多于总时间
        if (dt) cpu = (int)(1000ULL * (uint64_t)(dt - di) / (uint64_t)dt);
        if (cpu > 1000) cpu = 1000;
    }
    s_last_ticks = t;
    s_last_idle = idle;

    for (int i = 0; i < g_count; i++) {
        proc_t* p = &g_procs[i];
        if (p->state != PROC_RUNNING) continue;
        p->cpu_permille = cpu;                   // 实测 (系统整体), 非 per-process
        p->cpu_time_ms += (uint64_t)dt_ms;       // 墙上时间累计
    }
    if (g_count > 0 && g_procs[0].state == PROC_RUNNING)
        g_procs[0].mem_kb = (uint32_t)(kheap_used() / 1024u);
}

const char* proc_type_str(proc_type_t t) {
    switch (t) {
        case PROC_SYS_NECESSARY: return "SYS ";
        case PROC_SYS_OPTIONAL:  return "OPT ";
        default:                 return "APP ";
    }
}
const char* proc_state_str(proc_state_t s) {
    switch (s) {
        case PROC_RUNNING:    return "running";
        case PROC_SUSPENDED:  return "suspend";
        default:              return "ended  ";
    }
}

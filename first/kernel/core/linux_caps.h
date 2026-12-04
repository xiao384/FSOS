// linux_caps.h - Linuxulator 运行支撑能力位接口
//
// 汇总 Chrome 运行所需的五类能力位 (依赖装载/多线程/套接字/图形/内存)
// 与内存预算, 供 chrome.c 启动前置条件门控消费 (design §2.2.2(3))。
// 只读查询, 无副作用; 能力位随 P1-P5 阶段推进逐步置位。
#ifndef LINUX_CAPS_H
#define LINUX_CAPS_H

#include <stdint.h>

typedef struct {
    int      interp;       /* 依赖库/动态链接装载能力 (P1) */
    int      threads;      /* 多线程能力 (P2) */
    int      futex;        /* 线程同步能力 (P2) */
    int      sockets;      /* 网络套接字能力 (P3) */
    int      gfx;          /* 图形输出能力 (P4) */
    int      mem_ok;       /* 可用内存是否达到预算 (P5) */
    uint64_t mem_budget;   /* 目标内存预算 (字节), 编译期标定 */
} linux_caps_t;

// linux_caps_first_missing 返回值: 首个缺失能力枚举, 0 表示全满足
enum {
    LINUX_CAP_OK       = 0,
    LINUX_CAP_INTERP   = 1,   /* 依赖/动态链接缺失 */
    LINUX_CAP_THREADS  = 2,   /* 多线程缺失 */
    LINUX_CAP_FUTEX    = 3,   /* futex 同步缺失 */
    LINUX_CAP_SOCKETS  = 4,   /* 套接字缺失 */
    LINUX_CAP_GFX      = 5,   /* 图形缺失 */
    LINUX_CAP_MEM      = 6    /* 内存不足 */
};

// 只读快照: 填入当前能力位与内存预算
void linux_caps_get(linux_caps_t* out);

// 返回首个缺失能力枚举, 0 表示全部满足; 按固定优先级归类降级原因
int  linux_caps_first_missing(const linux_caps_t* c);

#endif // LINUX_CAPS_H
// linux_caps.c - 能力位汇总与缺失归类实现
//
// linux_caps_get 调用 linux_caps_probe (由 linux.c 上报真实能力) 并填入编译期内存预算;
// linux_caps_first_missing 按固定优先级返回首个缺失项, 供 chrome.c 归类降级原因。
#include "linux_caps.h"

#ifndef LINUX_CAPS_MEM_BUDGET
#define LINUX_CAPS_MEM_BUDGET ((uint64_t)256 * 1024 * 1024)   /* Chrome 最小内存预算 256MB */
#endif

// 由 Linuxulator (linux.c) 上报真实支撑能力; 测试中可桩化
void linux_caps_probe(linux_caps_t* out);

void linux_caps_get(linux_caps_t* out){
    if (!out) return;
    linux_caps_probe(out);
    out->mem_budget = LINUX_CAPS_MEM_BUDGET;
}

int linux_caps_first_missing(const linux_caps_t* c){
    if (!c) return LINUX_CAP_INTERP;
    if (!c->interp)  return LINUX_CAP_INTERP;
    if (!c->threads) return LINUX_CAP_THREADS;
    if (!c->futex)   return LINUX_CAP_FUTEX;
    if (!c->sockets) return LINUX_CAP_SOCKETS;
    if (!c->gfx)     return LINUX_CAP_GFX;
    if (!c->mem_ok)  return LINUX_CAP_MEM;
    return LINUX_CAP_OK;
}
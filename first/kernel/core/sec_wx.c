// sec_wx.c - K3-T2 W^X: 用户页拒绝 RW+X, 数据页强制 NX。
//
// paging.c 只经函数指针调用本策略（不反向 include），NULL 时行为与今日一致。
#include "sec_wx.h"
#include "paging.h"

static int g_enabled;
static int g_nxe;
static int g_wp;
static const char* g_reason = "disabled";

#ifndef FSOS_WX_HOST_TEST
static uint64_t read_cr0(void) {
    uint64_t value;
    __asm__ volatile("mov %%cr0, %0" : "=r"(value));
    return value;
}
static uint64_t read_efer(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080));
    return ((uint64_t)hi << 32) | lo;
}
#else
static uint64_t g_host_cr0 = 1ULL << 16;
static uint64_t g_host_efer = 1ULL << 11;
static uint64_t read_cr0(void) { return g_host_cr0; }
static uint64_t read_efer(void) { return g_host_efer; }
#endif

int wx_init(int enable) {
    uint64_t cr0 = read_cr0();
    uint64_t efer = read_efer();
    g_nxe = (int)((efer >> 11) & 1);
    g_wp = (int)((cr0 >> 16) & 1);
    if (!enable) {
        g_enabled = 0;
        g_reason = "disabled";
        return 0;
    }
    if (!g_nxe || !g_wp) {
        g_enabled = 0;
        g_reason = "unsupported";
        return -95;   /* -EOPNOTSUPP */
    }
    g_enabled = 1;
    g_reason = "ok";
    return 0;
}

int wx_enabled(void) { return g_enabled; }

int wx_check(uint64_t vaddr, uint64_t flags) {
    if (!g_enabled) return 0;
    if (!(flags & PG_USER)) return 0;
    /* 用户页: 同时可写可执行 -> -EACCES(13); 可写数据页由调用方显式带 PG_NX。 */
    if ((flags & PG_RW) && !(flags & PG_NX)) return -13;
    return 0;
}

static int append(char* out, int cap, int pos, const char* text) {
    while (text && *text && pos < cap - 1) out[pos++] = *text++;
    out[pos] = 0;
    return pos;
}

int wx_status(char* out, int cap) {
    if (!out || cap <= 0) return -22;
    int pos = 0;
    pos = append(out, cap, pos, g_enabled ? "wx=on" : "wx=off");
    pos = append(out, cap, pos, g_nxe ? " nxe=1" : " nxe=0");
    pos = append(out, cap, pos, g_wp ? " wp=1" : " wp=0");
    pos = append(out, cap, pos, " reason=");
    pos = append(out, cap, pos, g_reason);
    pos = append(out, cap, pos, "\n");
    return pos;
}
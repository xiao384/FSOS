// sec_kptr.c - K3-T3 kptr_restrict: 非特权读内核地址返回 0。
//
// cred 尚未冻结: 特权主体临时按 "pid==0 (内核主线程/登录会话)" 判定,
// 在 notes.md 标注为受限主体, 不冒充完整 cred。
#include "sec_kptr.h"
#include "sched.h"
#include "serial.h"

static int g_level = 1;
static int g_warned;

int kptr_set_restrict(int level) {
    if (level < 0 || level > 2) {
        if (!g_warned) {
            g_warned = 1;
            serial_debug_puts("[degrade] feature=kptr reason=badlevel\r\n");
        }
        g_level = 1;
        return -22;   /* -EINVAL */
    }
    g_level = level;
    return 0;
}

int kptr_restrict(void) { return g_level; }

int kptr_privileged(void) {
    return sched_current_pid() == 0;
}

uint64_t kptr_mask(uint64_t addr) {
    if (g_level == 0) return addr;
    return kptr_privileged() ? addr : 0;
}

int kptr_status(char* out, int cap) {
    const char* text = g_level == 0 ? "kptr_restrict=0\n" :
                       g_level == 1 ? "kptr_restrict=1\n" : "kptr_restrict=2\n";
    int pos = 0;
    while (text[pos] && pos < cap - 1) { out[pos] = text[pos]; pos++; }
    if (cap > 0) out[pos] = 0;
    return pos;
}
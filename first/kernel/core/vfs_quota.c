// vfs_quota.c - K4-T5 软/硬阈值（FS2 未冻结，只做阈值判定与 -ENOSPC）。
//
// 硬阈值返回 -ENOSPC 但不删除任何旧数据；阈值来自 /etc/fsos.conf
// (fs_quota_soft_pct / fs_quota_hard_pct)，非法值回落默认 80/95。
#include "vfs_quota.h"
#include "config.h"
#include "syslog.h"

static int g_soft = 80;
static int g_hard = 95;
static int g_warned;

static int valid_pair(int soft, int hard) {
    return soft > 0 && hard > 0 && soft < hard && hard <= 100;
}

void vfs_quota_init(void) {
    int soft = config_get_int("fs_quota_soft_pct", 80);
    int hard = config_get_int("fs_quota_hard_pct", 95);
    if (!valid_pair(soft, hard)) {
        syslog(SYSLOG_WARN, "[degrade] feature=quota reason=badcfg");
        soft = 80;
        hard = 95;
    }
    g_soft = soft;
    g_hard = hard;
    g_warned = 0;
}

int vfs_quota_set(int soft, int hard) {
    if (!valid_pair(soft, hard)) return -22;   /* -EINVAL */
    g_soft = soft;
    g_hard = hard;
    g_warned = 0;
    return 0;
}

int vfs_quota_soft_pct(void) { return g_soft; }
int vfs_quota_hard_pct(void) { return g_hard; }

int vfs_quota_check(uint64_t used, uint64_t total) {
    if (!total) return -22;
    uint64_t pct = (used * 100ULL) / total;
    if (pct >= (uint64_t)g_hard) {
        syslog(SYSLOG_ERROR, "quota: hard limit used=%u%% limit=%d%%",
               (unsigned)pct, g_hard);
        return -28;                            /* -ENOSPC, 旧数据保留 */
    }
    if (pct >= (uint64_t)g_soft && !g_warned) {
        g_warned = 1;
        syslog(SYSLOG_WARN, "quota: soft limit used=%u%% limit=%d%%",
               (unsigned)pct, g_soft);
    }
    return 0;
}
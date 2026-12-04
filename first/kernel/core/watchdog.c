// watchdog.c - K4-T2 看门狗闭环实现（检测 → 处置 → 计数持久化）。
#include "watchdog.h"
#include "syslog.h"
#include "idt.h"      // get_ticks()
#include "sched.h"
#include "power.h"
#include "ata.h"
#include "layout.h"
#include <string.h>

#define WD_CFG_LBA   (LBA_SYSCONF + 1)
#define WD_CFG_MAGIC 0x32444657u   /* 'WFD2' */
#define WD_CFG_VER   1

typedef struct { const char* name; uint32_t last; int used; int pid; int strikes; } wd_t;

typedef struct {
    uint32_t magic;
    uint32_t ver;
    uint32_t stall_count;
    uint32_t reboot_issued;
    uint8_t  pad[496];
} wd_cfg_t;

static wd_t   g_wd[WATCHDOG_MAX];
static int    g_n = 0;
static uint32_t g_last_tick = 0;
static int    g_stall_reported = 0;
static wd_action_t g_action = WD_ACT_REBOOT_ONCE;
static wd_cfg_t g_cfg;
static int    g_cfg_ok = 0;

static void wd_cfg_load(void) {
    memset(&g_cfg, 0, sizeof g_cfg);
    if (ata_read_sectors(WD_CFG_LBA, 1, &g_cfg) == 0 &&
        g_cfg.magic == WD_CFG_MAGIC && g_cfg.ver == WD_CFG_VER) {
        g_cfg_ok = 1;
        return;
    }
    memset(&g_cfg, 0, sizeof g_cfg);
    g_cfg.magic = WD_CFG_MAGIC;
    g_cfg.ver = WD_CFG_VER;
    g_cfg_ok = 1;
}

static void wd_cfg_save(void) {
    if (g_cfg_ok) ata_write_sectors(WD_CFG_LBA, 1, &g_cfg);
}

void watchdog_init(void) {
    g_n = 0;
    g_last_tick = get_ticks();
    g_stall_reported = 0;
    wd_cfg_load();
    syslog(SYSLOG_INFO, "watchdog: supervisor started (%d slots, stall=%u)",
           WATCHDOG_MAX, g_cfg.stall_count);
    wd_status(0, 0);   /* no-op: keep signature referenced */
}

int watchdog_register(const char* name) {
    if (g_n >= WATCHDOG_MAX) return -1;
    g_wd[g_n].name = name;
    g_wd[g_n].last = get_ticks();
    g_wd[g_n].used = 1;
    g_wd[g_n].pid = sched_current_pid();
    g_wd[g_n].strikes = 0;
    return g_n++;
}

void watchdog_feed(int id) {
    if (id >= 0 && id < g_n) {
        g_wd[id].last = get_ticks();
        g_wd[id].strikes = 0;
    }
}

void wd_set_action(wd_action_t action) { g_action = action; }
wd_action_t wd_action(void) { return g_action; }
int wd_stall_count(void) { return (int)g_cfg.stall_count; }

void wd_tick(uint32_t now) {
    if (!g_last_tick) { g_last_tick = now; return; }
    uint32_t delta = now - g_last_tick;
    g_last_tick = now;
    if (delta < WATCHDOG_STALL_MS) return;

    g_cfg.stall_count++;
    wd_cfg_save();
    g_stall_reported = 1;
    syslog(SYSLOG_ERROR, "watchdog: stall %ums count=%u action=%d",
           (unsigned)delta, g_cfg.stall_count, (int)g_action);
    if (g_action == WD_ACT_LOG) return;
    if (g_cfg.stall_count == 1 && g_action == WD_ACT_REBOOT_ONCE) {
        syslog(SYSLOG_SECURITY, "watchdog: reboot once after first stall");
        if (reboot_system() != 0) {
            syslog(SYSLOG_ERROR, "watchdog: reboot unsupported -> halt + dump");
            kpanic("watchdog reboot unsupported");
        }
        return;
    }
    syslog(SYSLOG_ERROR, "watchdog: second stall -> halt + dump");
    kpanic("watchdog stall #2");
}

void watchdog_monitor(void) {
    uint32_t now = get_ticks();

    if (g_last_tick && now == g_last_tick) {
        if (!g_stall_reported) {
            syslog(SYSLOG_ERROR, "watchdog: SCHEDULER STALL reported");
            g_stall_reported = 1;
        }
    } else {
        g_stall_reported = 0;
    }

    for (int i = 0; i < g_n; i++) {
        if (!g_wd[i].used) continue;
        if (g_wd[i].last && (now - g_wd[i].last) > WATCHDOG_TIMEOUT) {
            g_wd[i].strikes++;
            if (g_wd[i].strikes >= 2) {
                syslog(SYSLOG_SECURITY, "[wd] task=%s pid=%d timeout=%d action=kill",
                       g_wd[i].name, g_wd[i].pid, WATCHDOG_TIMEOUT);
                if (g_wd[i].pid > 0) sched_terminate(g_wd[i].pid);
                g_wd[i].used = 0;   /* 豁免: 已终止, 不再重复匹配 */
            } else {
                syslog(SYSLOG_WARN, "[wd] task=%s pid=%d timeout=%d action=warn",
                       g_wd[i].name, g_wd[i].pid, WATCHDOG_TIMEOUT);
                g_wd[i].last = now;
            }
        }
    }

    syslog_flush();
}

static int wd_append(char* out, int cap, int pos, const char* text) {
    while (text && *text && pos < cap - 1) out[pos++] = *text++;
    if (cap > 0) out[pos] = 0;
    return pos;
}

void wd_status(char* out, int cap) {
    if (!out || cap <= 0) return;
    int pos = 0;
    pos = wd_append(out, cap, pos, "watchdog: stalls=");
    char num[16];
    int n = g_cfg.stall_count, k = 0;
    if (n == 0) num[k++] = '0';
    while (n > 0) { num[k++] = (char)('0' + n % 10); n /= 10; }
    for (int i = k - 1; i >= 0; i--) { if (pos < cap - 1) out[pos++] = num[i]; }
    pos = wd_append(out, cap, pos, "\n");
}
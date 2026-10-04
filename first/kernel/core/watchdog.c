// watchdog.c - 看门狗 / 故障监测实现 (见 watchdog.h)
#include "watchdog.h"
#include "syslog.h"
#include "idt.h"      // get_ticks()
#include "kutil.h"

typedef struct { const char* name; uint32_t last; int used; } wd_t;

static wd_t   g_wd[WATCHDOG_MAX];
static int    g_n = 0;
static uint32_t g_last_ticks = 0;
static int    g_stall_reported = 0;

void watchdog_init(void){
    g_n = 0;
    g_last_ticks = get_ticks();
    g_stall_reported = 0;
    syslog(SYSLOG_INFO, "watchdog: supervisor started (%d slots)", WATCHDOG_MAX);
}

int watchdog_register(const char* name){
    if(g_n >= WATCHDOG_MAX) return -1;
    g_wd[g_n].name = name;
    g_wd[g_n].last = get_ticks();
    g_wd[g_n].used = 1;
    return g_n++;
}

void watchdog_feed(int id){
    if(id >= 0 && id < g_n) g_wd[id].last = get_ticks();
}

// 由桌面主循环每秒调用: 检测系统卡死 + 各任务喂狗超时
void watchdog_monitor(void){
    uint32_t now = get_ticks();

    // (1) 调度器停滞: 两次调用间滴答未推进 => 系统失去响应。
    // 诚实说明: 本函数由桌面主循环调用, 只能"报告"停滞, 不做任何自动恢复
    // (在无 tick 的状态下重新初始化 PIT/PIC 风险远大于收益)。原措辞
    // "attempting soft recovery" 描述了一个并不存在的行为。
    if(g_last_ticks && now == g_last_ticks){
        if(!g_stall_reported){
            syslog(SYSLOG_ERROR, "watchdog: SCHEDULER STALL (no tick advance); report only, no auto-recovery");
            g_stall_reported = 1;
        }
    } else {
        g_stall_reported = 0;
    }
    g_last_ticks = now;

    // (2) 任务失响应: 超过阈值未喂狗
    for(int i=0;i<g_n;i++){
        if(!g_wd[i].used) continue;
        if(g_wd[i].last && (now - g_wd[i].last) > WATCHDOG_TIMEOUT){
            // 原措辞 "(recovering)" 会让人以为任务被重启; 实际只是重置计时以抑制刷屏。
            syslog(SYSLOG_WARN, "watchdog: task '%s' unresponsive >%dms; timer reset, task not restarted",
                   g_wd[i].name, WATCHDOG_TIMEOUT);
            g_wd[i].last = now;   // 仅重置计时, 不重启任何任务
        }
    }

    // 顺便把新增日志落盘
    syslog_flush();
}

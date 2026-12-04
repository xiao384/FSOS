// watchdog.h - 看门狗 / 故障监测 (稳定性支柱)
//
// 监测两件事: (1) 调度器是否仍在推进; (2) 已注册任务是否按期喂狗。
// K4-T2 起增加闭环处置: 停滞 #1 记录并热重启一次; #2 停机 + 转储。
#ifndef WATCHDOG_H
#define WATCHDOG_H
#include <stdint.h>

#define WATCHDOG_MAX      16
#define WATCHDOG_TIMEOUT  10000   // 任务 10s 未喂狗视为失响应 (ms)
#define WATCHDOG_STALL_MS 5000    // 调度器 5s 无 tick 推进

typedef enum {
    WD_ACT_LOG = 0,
    WD_ACT_REBOOT_ONCE,
    WD_ACT_HALT
} wd_action_t;

void watchdog_init(void);
int  watchdog_register(const char* name);   // 返回 id (喂狗用)
void watchdog_feed(int id);                  // 任务定期调用, 证明自己存活
void watchdog_monitor(void);                 // 由桌面主循环每秒调用一次
void wd_tick(uint32_t now);                  // 由 sched_tick_isr 每 tick 调用
void wd_set_action(wd_action_t action);
wd_action_t wd_action(void);
int  wd_stall_count(void);
void wd_status(char* out, int cap);

#endif // WATCHDOG_H
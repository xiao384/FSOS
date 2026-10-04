// watchdog.h - 看门狗 / 故障监测 (稳定性支柱)
//
// 监测两件事: (1) 调度器是否仍在推进 (系统是否卡死); (2) 已注册任务是否按期
// "喂狗" (应用是否失去响应)。异常时写入 syslog 并尽可能软恢复, 而非直接死机。
#ifndef WATCHDOG_H
#define WATCHDOG_H
#include <stdint.h>

#define WATCHDOG_MAX      16
#define WATCHDOG_TIMEOUT  10000   // 任务 10s 未喂狗视为失响应 (ms)

void watchdog_init(void);
int  watchdog_register(const char* name);   // 返回 id (喂狗用)
void watchdog_feed(int id);                  // 任务定期调用, 证明自己存活
void watchdog_monitor(void);                 // 由桌面主循环每秒调用一次

#endif // WATCHDOG_H

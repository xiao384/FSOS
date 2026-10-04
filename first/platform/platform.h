// platform.h - Platform API (gui_full_upgrade Phase 15)
//
// 本层是"宿主能力桥接"的接口占位, **不是**已完成的抽象层。FSOS 只有裸机实现
// (HOST_FSOS, first/platform/platform.c), 没有 host_win.c / host_mac.c / host_linux.c;
// 其中多数入口当前是未实现的桩, 返回值已按"失败"语义统一 (详见每个函数注释)。
// 调用方必须按返回值判断可用性, 不得假定这些能力存在。
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>

// ---- 宿主平台 ----
typedef enum {
    HOST_FSOS = 0,
    HOST_WINDOWS,
    HOST_MACOS,
    HOST_LINUX,
} host_platform_t;

// 获取当前宿主平台 (已实现: 恒为 HOST_FSOS)
host_platform_t host_get_platform(void);

// 打开文件: **未实现**, 恒返回 -1 (裸机无外部程序打开语义)
int platform_open_file(const char* path);

// 保存文件: **未实现**, 恒返回 -1 (未接入 VFS)。
// 后果: 依赖它的沙盒审计/策略/信任列表降级为仅内存模式。
// 契约: 0=成功, 非 0=失败 (不要为了"看起来能用"而返回 0)。
int platform_save_file(const char* path, const char* data, int len);

// 启动进程: **未实现**, 恒返回 -1 (裸机无宿主进程模型)
int platform_launch_process(const char* cmd);

// 剪贴板: **未实现**, 恒返回 -1 (无系统级剪贴板对象)
int platform_clipboard_get(char* dst, int dst_size);
int platform_clipboard_set(const char* text);

// 通知 (已实现: 写入内核统一日志 syslog, 可在"系统日志"应用查看)
void platform_notify(const char* message);

// 环境变量 (已实现: 读取内核配置库 /etc/fsos.conf 的同名键);
// 未配置返回 NULL。
const char* platform_get_env(const char* name);

#endif // PLATFORM_H

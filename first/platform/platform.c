// platform.c - Platform API 实现 (gui_full_upgrade Phase 15)
//
// FSOS 裸机实现, 不依赖宿主操作系统。
//
// 实现状态 (与 platform.h 的说明保持一致, 勿把桩写成"可用能力"):
//   已实现: host_get_platform / platform_notify (内核统一日志) / platform_get_env (配置库)
//   未实现: platform_open_file / platform_save_file / platform_launch_process /
//           platform_clipboard_get / platform_clipboard_set
//           —— 一律返回 -1 (明确失败), 绝不返回 0 假装成功。
#include "platform.h"
#include "syslog.h"
#include "config.h"
#include "serial.h"    // 通知同时回显串口: 无窗口 (QEMU -serial) 时也能看到

host_platform_t host_get_platform(void) { return HOST_FSOS; }

// 未实现: 裸机没有"交给外部程序打开文件"的概念
int platform_open_file(const char* path) { (void)path; return -1; }

// 未实现: 写盘尚未接入 VFS (vfs_open/vfs_write), 恒返回 -1。
// 影响 (明确且安全): 沙盒审计/策略/信任列表据此降级为"仅内存"模式,
//   见 sandbox_audit.c 的 g_audit_persist_disabled 路径。
// 实装要求: 用 VFS 实现, 并保持 0=成功 / 非 0=失败 的契约 (调用方按此判断降级)。
int platform_save_file(const char* path, const char* data, int len) {
    (void)path; (void)data; (void)len;
    return -1;
}

// 未实现: 裸机没有宿主进程模型 (应用是内核内模块, 不是子进程)
int platform_launch_process(const char* cmd) { (void)cmd; return -1; }

// 未实现: 没有系统级剪贴板对象。旧实现返回 0 (=成功) 却什么都不做,
// 会让调用方以为复制/粘贴成功, 因此改为明确失败。
int platform_clipboard_get(char* dst, int dst_size) {
    (void)dst; (void)dst_size;
    return -1;
}
int platform_clipboard_set(const char* text) { (void)text; return -1; }

// 已实现: 通知写入内核统一日志 (环形缓冲 + 串口, 可在"系统日志"应用查看),
// 并回显串口, 便于无窗口 (QEMU -serial) 场景下验证。
// 消息是数据不是格式串: 必须用 "%s" 传递, 避免消息里的 % 被当作格式符。
void platform_notify(const char* message) {
    if (!message || !message[0]) return;
    syslog(SYSLOG_INFO, "%s", message);
    for (const char* p = message; *p; p++) serial_debug_putc(*p);
    serial_debug_putc('\r');
    serial_debug_putc('\n');
}

// 已实现: "环境变量"即内核配置库 (/etc/fsos.conf 的 key=value 文本)。
// 未配置返回 0 (NULL), 与 config_get 的语义一致。
const char* platform_get_env(const char* name) {
    if (!name || !name[0]) return 0;
    return config_get(name);
}

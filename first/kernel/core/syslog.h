// syslog.h - 内核统一日志 / 审计 (监控与稳定性支柱)
//
// 提供分级环形日志 (INFO/WARN/ERROR/SECURITY/DEBUG), 内存中保留最近 256 条,
// 并尽力持久化到 /var/log/messages。SECURITY 级用于记录登录成败、权限变更等
// 安全事件, 供"系统日志"应用与"安全中心"审计页查看。
#ifndef SYSLOG_H
#define SYSLOG_H
#include <stdint.h>

enum {
    SYSLOG_INFO    = 0,
    SYSLOG_WARN    = 1,
    SYSLOG_ERROR   = 2,
    SYSLOG_SECURITY= 3,
    SYSLOG_DEBUG   = 4
};

void syslog_init(void);
void syslog(int level, const char* fmt, ...);   // 变参格式化, 支持 %d %u %x %s %c %%
int  syslog_count(void);
// 按时间顺序读取: idx 0..count-1 (最旧..最新); 返回复制字节数或负错误
int  syslog_read(int idx, int* level, char* buf, int bufsz);
void syslog_flush(void);                         // 将新增条目写回磁盘

// 内核致命错误: 记录后停机 (容错/可观测性)
void kpanic(const char* msg);

#endif // SYSLOG_H

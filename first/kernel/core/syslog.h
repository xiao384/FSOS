// syslog.h - 内核统一日志 / 审计 (监控与稳定性支柱)
//
// K0-T5: 结构化双环
//   - 主环 4096 条 (64B/条 ≈256KB): INFO/WARN/ERROR/DEBUG + SECURITY 副本
//   - SEC 保留环 512 条 (≈32KB): 只存 SECURITY, 普通日志滚动不得挤出
// 旧 syslog_read(idx,*level,buf,bufsz) 签名与返回语义保持不变 (返回 msg 纯文本)。
#ifndef SYSLOG_H
#define SYSLOG_H

#include <stddef.h>
#include <stdint.h>

enum {
    SYSLOG_INFO    = 0,
    SYSLOG_WARN    = 1,
    SYSLOG_ERROR   = 2,
    SYSLOG_SECURITY= 3,
    SYSLOG_DEBUG   = 4,
    SYSLOG_LEVELS  = 5
};

#define SYSLOG_RING_CAPACITY 4096
#define SYSLOG_SEC_CAPACITY  512
#define SYSLOG_MOD_LEN       6
#define SYSLOG_MSG_LEN       38

typedef struct {
    uint64_t ts_us;                 /* get_ticks()*1000 (tick=1ms) */
    uint32_t seq;                   /* 全局递增序号 */
    uint16_t level;                 /* SYSLOG_* */
    uint16_t cpu;                   /* 单核固定 0 */
    int32_t  pid;                   /* sched_current_pid() */
    char     mod[SYSLOG_MOD_LEN];   /* syslog_mod_set 设定的短模块名 */
    char     msg[SYSLOG_MSG_LEN];   /* 已格式化文本 (最长 37 字符) */
} syslog_entry_t;                   /* 64B */

void syslog_init(void);
void syslog(int level, const char* fmt, ...);
int  syslog_count(void);
int  syslog_read(int idx, int* level, char* buf, int bufsz);   /* 旧接口, 语义不变 */
int  syslog_read_ex(int idx, unsigned level_mask, const char* mod,
                    syslog_entry_t* out);
int  syslog_security_count(void);
size_t syslog_bss_bytes(void);
void syslog_mod_set(const char* mod);
void syslog_flush(void);
void kpanic(const char* msg);

#endif
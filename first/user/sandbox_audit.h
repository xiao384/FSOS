// sandbox_audit.h - 审计日志模块
// 先写后执行原则: 关键操作必须 audit_write 返回 1 后方可执行
// 不可篡改: 仅追加写入, 无修改/删除接口
#ifndef SANDBOX_AUDIT_H
#define SANDBOX_AUDIT_H

#include "sandbox.h"

// 审计事件类型
typedef enum {
    SANDBOX_AUDIT_TEST = 0,
    SANDBOX_AUDIT_ADMIT,
    SANDBOX_AUDIT_BYPASS,
    SANDBOX_AUDIT_TRUST_CHANGE,
    SANDBOX_AUDIT_POLICY_CHANGE,
} sandbox_audit_type_t;

// 审计事件
typedef struct {
    sandbox_audit_type_t type;
    char operator[32];
    char target_software[64];
    uint32_t timestamp;
    char decision_result[16];
    char test_verdict[16];
    char bypass_reason[128];
    char change_diff[256];
} sandbox_audit_event_t;

// 审计检索过滤器
typedef struct {
    uint32_t time_start;
    uint32_t time_end;
    char operator_filter[32];
    char software_filter[64];
    sandbox_audit_type_t type_filter;
} sandbox_audit_filter_t;

// 模块初始化: 清空内存环形缓冲
// 注意: 从磁盘恢复历史日志**未实现** (无文件读取通道); platform_save_file 为桩,
// 因此落盘持久化当前必然失败并降级为"仅内存"模式 (见 sandbox_audit.c)。
int sandbox_audit_init(void);

// 写入审计事件 (先写后执行)
// 返回: 1=成功, 0=写入失败(关键操作应阻断)
int sandbox_audit_write(const sandbox_audit_event_t* event);

// 检索审计日志
// 返回: 匹配条目数, -1=检索超时
int sandbox_audit_query(const sandbox_audit_filter_t* filter,
                        sandbox_audit_event_t* results_out, int max_count);

#endif // SANDBOX_AUDIT_H
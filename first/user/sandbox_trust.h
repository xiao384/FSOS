// sandbox_trust.h - 信任列表管理模块
#ifndef SANDBOX_TRUST_H
#define SANDBOX_TRUST_H

#include "sandbox.h"

// 信任来源
typedef enum {
    SANDBOX_TRUST_SYSTEM = 0,
    SANDBOX_TRUST_USER_ADD,
    SANDBOX_TRUST_AUTO,
} sandbox_trust_source_t;

// 信任列表项
typedef struct {
    char package_id[64];
    sandbox_trust_source_t source;
    uint32_t add_timestamp;
    char operator[32];
} sandbox_trust_entry_t;

// 初始化: 清空内存信任列表
// 注意: 从磁盘加载**未实现** (本层没有文件读取通道, platform_save_file 亦为桩),
// 因此信任列表是"进程内有效、重启即空"的 —— 使用方不要假定它跨重启保留。
int sandbox_trust_init(void);

// 查询完整信任列表
int sandbox_trust_query(sandbox_trust_entry_t* list_out, int max_count);

// 匹配: 检查软件包是否在信任列表
int sandbox_trust_match(const char* package_id);

// 添加 (仅管理员)
int sandbox_trust_add(const char* package_id, sandbox_trust_source_t source,
                      const char* operator_name);

// 移除 (仅管理员)
int sandbox_trust_remove(const char* package_id, const char* operator_name);

// 自动加入 (测试通过后由 core 调用)
int sandbox_trust_auto_add(const char* package_id);

#endif // SANDBOX_TRUST_H
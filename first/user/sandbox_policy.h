// sandbox_policy.h - 沙盒策略配置模块
#ifndef SANDBOX_POLICY_H
#define SANDBOX_POLICY_H

#include "sandbox.h"

// 默认策略 (spec 4.1.3 默认配额)
void sandbox_policy_default(sandbox_policy_t* policy_out);

// 加载策略 (从持久化或默认)
int sandbox_policy_load(sandbox_policy_t* policy_out);

// 保存策略 (仅管理员, 含校验+审计)
// 返回: 1=成功, 0=权限不足/校验失败/存储失败
int sandbox_policy_save(const sandbox_policy_t* policy, const char* operator_name);

// 校验策略合法性 (返回 1=合法, 0=非法)
int sandbox_policy_validate(const sandbox_policy_t* policy, char* err_out, int err_size);

// 测试结束后通知策略切换 (pending -> active)
void sandbox_policy_notify_test_done(void);

// 标记测试进行中状态
void sandbox_policy_set_test_in_progress(int in_progress);

#endif // SANDBOX_POLICY_H
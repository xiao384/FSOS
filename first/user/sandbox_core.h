// sandbox_core.h - 准入编排模块 (顶层入口)
#ifndef SANDBOX_CORE_H
#define SANDBOX_CORE_H

#include "sandbox.h"

// 系统初始化: 加载信任列表/策略/规则集
// 幂等: 重复调用直接返回 1, 不清空已加载的信任列表/审计环形缓冲。
// 无需调用方保证时序: sandbox_is_available()/sandbox_admit() 首次使用时会惰性自举。
// 返回: 1=成功, 0=部分失败(已降级, 仍可用)
int sandbox_init(void);

// 查询沙盒是否可用 (首次调用会惰性自举初始化)
int sandbox_is_available(void);

// 准入编排主入口: 安装流程调用
// 决策映射: HARMLESS(且报告完整)=ALLOW, HARMFUL=DENY,
//           SUSPICIOUS / TIMEOUT / FAILED / INCOMPLETE=CONFIRM(需用户显式确认)。
// "未完成测试"绝不映射为 ALLOW。
// 返回: 1=决策已生成, 0=决策失败(应走降级)
int sandbox_admit(const sandbox_package_t* pkg, sandbox_admit_decision_t* decision);

// 降级准入: 沙盒不可用时直接放行+告警审计
// 返回: 1=已放行, 0=审计失败
int sandbox_admit_degraded(const sandbox_package_t* pkg);

// 设置绕过令牌 (由 sandbox_bypass_request 成功后调用)
void sandbox_set_bypass_token(const char* package_id);

#endif // SANDBOX_CORE_H
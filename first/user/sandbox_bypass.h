// sandbox_bypass.h - 绕过批准模块
#ifndef SANDBOX_BYPASS_H
#define SANDBOX_BYPASS_H

#include "sandbox.h"

// 管理员发起绕过批准: 权限校验(PERM_ADMIN) + 真实管理员口令二次确认 + 审计前置 + 放行
// 口令校验走用户库 (user_verify), 不再比对硬编码字符串。
// 成功后设置一次性绕过令牌 (sandbox_set_bypass_token), 下一次同一 package_id 的
// sandbox_admit 会以 SANDBOX_REASON_BYPASS 直接允许。
// 返回: 1=绕过成功(允许安装), 0=绕过失败(权限不足/密码错误/审计失败)
int sandbox_bypass_request(const sandbox_package_t* pkg,
                           sandbox_verdict_t verdict,
                           char* reason_out, int reason_size);

#endif // SANDBOX_BYPASS_H
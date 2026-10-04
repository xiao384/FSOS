// sandbox_bypass.c - 绕过批准实现
// 编排: 权限校验 -> 密码二次确认 -> 审计前置 -> 放行
#include "sandbox_bypass.h"
#include "sandbox_audit.h"
#include "sandbox_core.h"
#include "platform/permission.h"
#include "gui.h"
#include "user.h"      // 用户库 (kernel/core): 密码必须校验真实账户
#include <string.h>

// 操作者名: 取当前登录会话名; 未登录时退化为 "admin" (终端 root 流程)
static void sandbox_bypass_operator(char* out, int size) {
    const char* name = user_session_name();
    sandbox_str_copy(out, size, (name && name[0]) ? name : "admin");
}

// 密码二次确认: 校验真实管理员口令。
// 旧实现与硬编码字符串 "admin" 比较 —— 那是任何人都能猜到的万能口令。
// 现在走用户库公开 API: 会话用户是管理员则验其本人; 否则任一管理员口令匹配即通过
// (与"管理员口令提权"语义一致)。没有合适 API 时宁可拒绝, 也不退回硬编码口令。
static int sandbox_bypass_verify_password(const char* pass) {
    if (!pass || pass[0] == 0) return 0;

    int cur = user_session();
    if (cur >= 0) {
        const UserRec* u = user_get(cur);
        if (u && u->role == ROLE_ADMIN && user_verify(cur, pass) == 0) return 1;
    }
    for (int i = 0; i < user_count(); i++) {
        const UserRec* u = user_get(i);
        if (u && u->role == ROLE_ADMIN && user_verify(i, pass) == 0) return 1;
    }
    return 0;
}

static const char* sandbox_verdict_str(sandbox_verdict_t v) {
    switch (v) {
        case SANDBOX_VERDICT_HARMLESS:    return "harmless";
        case SANDBOX_VERDICT_SUSPICIOUS:  return "suspicious";
        case SANDBOX_VERDICT_HARMFUL:     return "harmful";
        case SANDBOX_VERDICT_TIMEOUT:     return "timeout";
        case SANDBOX_VERDICT_FAILED:      return "failed";
        case SANDBOX_VERDICT_INCOMPLETE:  return "incomplete";
        default: return "unknown";
    }
}

int sandbox_bypass_request(const sandbox_package_t* pkg,
                           sandbox_verdict_t verdict,
                           char* reason_out, int reason_size) {
    if (!pkg) return 0;

    if (!permission_check(PERM_ADMIN)) {
        return 0;
    }

    char password[32] = {0};
    int password_len = 0;
    char reason[128] = {0};
    int reason_len = 0;

    DialogField fields[2];
    memset(fields, 0, sizeof(fields));
    fields[0].label = "Password";
    fields[0].buf = password;
    fields[0].len = &password_len;
    fields[0].max = 31;
    fields[0].secret = 1;
    fields[1].label = "Reason";
    fields[1].buf = reason;
    fields[1].len = &reason_len;
    fields[1].max = 127;
    fields[1].secret = 0;

    if (!gui_dialog_form("Sandbox Bypass", fields, 2, "Allow", "Cancel")) {
        return 0;
    }

    if (!sandbox_bypass_verify_password(password)) {
        sandbox_audit_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = SANDBOX_AUDIT_BYPASS;
        sandbox_bypass_operator(ev.operator, sizeof(ev.operator));
        sandbox_str_copy(ev.target_software, sizeof(ev.target_software), pkg->id);
        sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "bypass_failed");
        sandbox_str_copy(ev.test_verdict, sizeof(ev.test_verdict), sandbox_verdict_str(verdict));
        sandbox_audit_write(&ev);
        return 0;
    }

    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_BYPASS;
    sandbox_bypass_operator(ev.operator, sizeof(ev.operator));
    sandbox_str_copy(ev.target_software, sizeof(ev.target_software), pkg->id);
    sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "bypass_allow");
    sandbox_str_copy(ev.test_verdict, sizeof(ev.test_verdict), sandbox_verdict_str(verdict));
    sandbox_str_copy(ev.bypass_reason, sizeof(ev.bypass_reason), reason);

    if (!sandbox_audit_write(&ev)) {
        return 0;      // 审计前置: 写不进去就不放行
    }

    // 放行令牌: 下一次针对同一 package_id 的 sandbox_admit 会以 BYPASS 依据直接允许
    // (sandbox_core 的 CheckBypass 状态; 令牌一次性, 用后即清)
    sandbox_set_bypass_token(pkg->id);

    if (reason_out && reason_size > 0) {
        sandbox_str_copy(reason_out, reason_size, reason);
    }
    return 1;
}
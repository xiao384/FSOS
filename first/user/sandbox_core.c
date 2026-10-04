// sandbox_core.c - 准入编排实现
// 状态机: CheckAvailable -> CheckTrust -> CheckBypass -> RunTest -> Judge -> Decision
#include "sandbox_core.h"
#include "sandbox_audit.h"
#include "sandbox_trust.h"
#include "sandbox_policy.h"
#include "sandbox_judge.h"
#include "sandbox_runner.h"
#include "platform/platform.h"
#include <string.h>

static int g_sandbox_available = 0;
static int g_inited = 0;
static char g_bypass_token[64] = {0};
static uint32_t g_core_tick = 0;

// 惰性自举: 全树没有启动路径调用 sandbox_init() (kernel.c 由核心模块维护),
// 若要求"必须先有人调用 sandbox_init", 子系统就永远是死的 (is_available() 恒 0,
// 准入恒走降级)。因此首次使用时自举, 且只自举一次。
static int sandbox_ensure_init(void) {
    if (!g_inited) sandbox_init();
    return g_sandbox_available;
}

// 准入审计: 统一构造 ADMIT 事件 (结论/判定字符串由调用方给出)
static void sandbox_audit_admit(const sandbox_package_t* pkg,
                                const char* result, const char* verdict) {
    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_ADMIT;
    sandbox_str_copy(ev.target_software, sizeof(ev.target_software), pkg ? pkg->id : "");
    sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), result ? result : "");
    sandbox_str_copy(ev.test_verdict, sizeof(ev.test_verdict), verdict ? verdict : "");
    sandbox_audit_write(&ev);
}

static const char* sandbox_verdict_str(sandbox_verdict_t v) {
    switch (v) {
        case SANDBOX_VERDICT_HARMLESS:   return "harmless";
        case SANDBOX_VERDICT_SUSPICIOUS: return "suspicious";
        case SANDBOX_VERDICT_HARMFUL:    return "harmful";
        case SANDBOX_VERDICT_TIMEOUT:    return "timeout";
        case SANDBOX_VERDICT_FAILED:     return "failed";
        case SANDBOX_VERDICT_INCOMPLETE: return "incomplete";
        default: return "unknown";
    }
}


int sandbox_init(void) {
    // 幂等: 重复调用不得清空信任列表/审计环形缓冲
    if (g_inited) return 1;

    sandbox_audit_init();
    sandbox_trust_init();

    sandbox_policy_t policy;
    sandbox_policy_load(&policy);

    sandbox_ruleset_t rules;
    sandbox_rules_load(SANDBOX_RULES_FILE, &rules);

    g_sandbox_available = 1;
    g_inited = 1;
    return 1;
}

// 沙盒是否可用: 惰性自举后再回答, 保证子系统真正参与准入判定
int sandbox_is_available(void) {
    return sandbox_ensure_init();
}

void sandbox_set_bypass_token(const char* package_id) {
    sandbox_str_copy(g_bypass_token, sizeof(g_bypass_token), package_id ? package_id : "");
}

int sandbox_admit(const sandbox_package_t* pkg, sandbox_admit_decision_t* decision) {
    if (!pkg || !decision) return 0;
    memset(decision, 0, sizeof(*decision));

    // 惰性自举: 首次准入时初始化信任列表/策略/规则集
    if (!sandbox_ensure_init()) return 0;

    // CheckTrust
    if (sandbox_trust_match(pkg->id)) {
        decision->result = SANDBOX_ADMIT_ALLOW;
        decision->reason = SANDBOX_REASON_TRUSTED;
        decision->timestamp = ++g_core_tick;
        sandbox_audit_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = SANDBOX_AUDIT_ADMIT;
        sandbox_str_copy(ev.target_software, sizeof(ev.target_software), pkg->id);
        sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "allow");
        sandbox_str_copy(ev.test_verdict, sizeof(ev.test_verdict), "trusted");
        sandbox_audit_write(&ev);
        return 1;
    }

    // CheckBypass
    if (g_bypass_token[0] != 0 && strncmp(g_bypass_token, pkg->id, 64) == 0) {
        g_bypass_token[0] = 0;
        decision->result = SANDBOX_ADMIT_ALLOW;
        decision->reason = SANDBOX_REASON_BYPASS;
        decision->timestamp = ++g_core_tick;
        sandbox_audit_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = SANDBOX_AUDIT_ADMIT;
        sandbox_str_copy(ev.target_software, sizeof(ev.target_software), pkg->id);
        sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "allow");
        sandbox_str_copy(ev.test_verdict, sizeof(ev.test_verdict), "bypass");
        sandbox_audit_write(&ev);
        return 1;
    }

    // RunTest
    sandbox_policy_t policy;
    sandbox_policy_load(&policy);
    sandbox_policy_set_test_in_progress(1);

    sandbox_test_report_t report;
    if (!sandbox_test_run(pkg, &policy, &report)) {
        sandbox_policy_set_test_in_progress(0);
        decision->result = SANDBOX_ADMIT_CONFIRM;
        decision->reason = SANDBOX_REASON_DEGRADED;
        decision->timestamp = ++g_core_tick;
        return 1;
    }

    sandbox_policy_set_test_in_progress(0);
    sandbox_policy_notify_test_done();

    decision->test_duration_sec = report.duration_sec;

    if (report.verdict == SANDBOX_VERDICT_TIMEOUT ||
        report.verdict == SANDBOX_VERDICT_FAILED ||
        report.verdict == SANDBOX_VERDICT_INCOMPLETE) {
        // 测试未完成绝不等于"无害": 默认要求用户显式确认 (绝不静默放行)。
        // 唯一例外: 静态判定已给出确凿危害证据 (黑名单命中/越界规则) 时直接拒绝。
        sandbox_ruleset_t rules;
        sandbox_rules_load(SANDBOX_RULES_FILE, &rules);

        // 先给保守初值: judge 在入参异常时会提前返回, 不留未初始化输出
        sandbox_verdict_t static_verdict = SANDBOX_VERDICT_INCOMPLETE;
        char static_risk[16];
        static_risk[0] = 0;
        sandbox_judge(report.events, report.event_count, &rules, &policy,
                      &static_verdict, static_risk);

        decision->timestamp = ++g_core_tick;
        sandbox_str_copy(decision->test_verdict, sizeof(decision->test_verdict),
                          sandbox_verdict_str(report.verdict));
        sandbox_str_copy(decision->risk_level, sizeof(decision->risk_level), static_risk);

        if (static_verdict == SANDBOX_VERDICT_HARMFUL) {
            decision->result = SANDBOX_ADMIT_DENY;
            decision->reason = SANDBOX_REASON_TEST_HARMFUL;
            sandbox_audit_admit(pkg, "deny", decision->test_verdict);
        } else {
            decision->result = SANDBOX_ADMIT_CONFIRM;
            decision->reason = SANDBOX_REASON_DEGRADED;
            sandbox_audit_admit(pkg, "confirm", decision->test_verdict);
        }
        return 1;
    }

    // Judge
    sandbox_ruleset_t rules;
    sandbox_rules_load(SANDBOX_RULES_FILE, &rules);

    sandbox_verdict_t verdict = SANDBOX_VERDICT_INCOMPLETE;
    char risk[16];   // judge 的 risk_out 契约是 16 字节 (最长 "critical"), 不能只给 8
    risk[0] = 0;
    sandbox_judge(report.events, report.event_count, &rules, &policy, &verdict, risk);

    sandbox_str_copy(decision->test_verdict, sizeof(decision->test_verdict),
                      sandbox_verdict_str(verdict));
    sandbox_str_copy(decision->risk_level, sizeof(decision->risk_level), risk);
    decision->timestamp = ++g_core_tick;

    switch (verdict) {
        case SANDBOX_VERDICT_HARMLESS:
            // 只有"完整且无害"的测试结论才允许静默放行; 报告不完整一律转待确认
            if (!report.complete) {
                decision->result = SANDBOX_ADMIT_CONFIRM;
                decision->reason = SANDBOX_REASON_DEGRADED;
                break;
            }
            decision->result = SANDBOX_ADMIT_ALLOW;
            decision->reason = SANDBOX_REASON_TEST_PASS;
            sandbox_trust_auto_add(pkg->id);
            break;
        case SANDBOX_VERDICT_HARMFUL:
            decision->result = SANDBOX_ADMIT_DENY;
            decision->reason = SANDBOX_REASON_TEST_HARMFUL;
            break;
        case SANDBOX_VERDICT_SUSPICIOUS:
            decision->result = SANDBOX_ADMIT_CONFIRM;
            decision->reason = SANDBOX_REASON_TEST_SUSPICIOUS;
            break;
        default:
            decision->result = SANDBOX_ADMIT_CONFIRM;
            decision->reason = SANDBOX_REASON_DEGRADED;
            break;
    }

    sandbox_audit_admit(pkg,
                        decision->result == SANDBOX_ADMIT_ALLOW ? "allow" :
                        decision->result == SANDBOX_ADMIT_DENY ? "deny" : "confirm",
                        sandbox_verdict_str(verdict));

    return 1;
}

int sandbox_admit_degraded(const sandbox_package_t* pkg) {
    if (!pkg) return 0;
    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_ADMIT;
    sandbox_str_copy(ev.target_software, sizeof(ev.target_software), pkg->id);
    sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "allow_degraded");
    sandbox_str_copy(ev.test_verdict, sizeof(ev.test_verdict), "degraded");
    return sandbox_audit_write(&ev);
}
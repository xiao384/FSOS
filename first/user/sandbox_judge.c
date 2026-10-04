// sandbox_judge.c - 危害判定实现
// 纯逻辑模块: 输入事件流+规则集+策略, 输出结论+评级
#include "sandbox_judge.h"
#include <string.h>

static int sandbox_risk_rank(const char* risk) {
    if (!risk) return 0;
    if (strcmp(risk, "low") == 0) return 1;
    if (strcmp(risk, "medium") == 0) return 2;
    if (strcmp(risk, "high") == 0) return 3;
    if (strcmp(risk, "critical") == 0) return 4;
    return 0;
}

void sandbox_rules_builtin_minimal(sandbox_ruleset_t* rules_out) {
    if (!rules_out) return;
    memset(rules_out, 0, sizeof(*rules_out));

    rules_out->rules[0].trigger_event = SANDBOX_EVENT_BOUNDARY_VIOLATION;
    sandbox_str_copy(rules_out->rules[0].pattern, 64, "");
    sandbox_str_copy(rules_out->rules[0].risk_level, 8, "high");
    rules_out->rules[0].is_harmful = 1;

    rules_out->rules[1].trigger_event = SANDBOX_EVENT_RESOURCE_EXCEED;
    sandbox_str_copy(rules_out->rules[1].pattern, 64, "");
    sandbox_str_copy(rules_out->rules[1].risk_level, 8, "medium");
    rules_out->rules[1].is_harmful = 0;

    rules_out->rules[2].trigger_event = SANDBOX_EVENT_PROCESS_CREATE;
    sandbox_str_copy(rules_out->rules[2].pattern, 64, "");
    sandbox_str_copy(rules_out->rules[2].risk_level, 8, "medium");
    rules_out->rules[2].is_harmful = 0;

    rules_out->rules[3].trigger_event = SANDBOX_EVENT_NETWORK;
    sandbox_str_copy(rules_out->rules[3].pattern, 64, "");
    sandbox_str_copy(rules_out->rules[3].risk_level, 8, "low");
    rules_out->rules[3].is_harmful = 0;

    rules_out->rule_count = 4;
}

int sandbox_rules_load(const char* path, sandbox_ruleset_t* rules_out) {
    (void)path;
    if (!rules_out) return 0;
    sandbox_rules_builtin_minimal(rules_out);
    return 1;
}

static int sandbox_match_blacklist(const sandbox_policy_t* policy,
                                    const sandbox_event_t* ev) {
    if (!policy || !ev) return 0;
    for (int i = 0; i < policy->blacklist_count; i++) {
        if (sandbox_str_prefix(ev->detail, policy->blacklist[i])) return 1;
    }
    return 0;
}

static int sandbox_match_whitelist(const sandbox_policy_t* policy,
                                    const sandbox_event_t* ev) {
    if (!policy || !ev) return 0;
    for (int i = 0; i < policy->whitelist_count; i++) {
        if (sandbox_str_prefix(ev->detail, policy->whitelist[i])) return 1;
    }
    return 0;
}

int sandbox_judge(const sandbox_event_t* events, int event_count,
                  const sandbox_ruleset_t* rules,
                  const sandbox_policy_t* policy,
                  sandbox_verdict_t* verdict_out, char* risk_out) {
    if (!verdict_out || !risk_out) return 0;
    if (!events && event_count > 0) return 0;

    sandbox_ruleset_t effective_rules;
    int used_builtin = 0;
    if (!rules || rules->rule_count == 0) {
        sandbox_rules_builtin_minimal(&effective_rules);
        used_builtin = 1;
    } else {
        effective_rules = *rules;
    }

    *verdict_out = SANDBOX_VERDICT_HARMLESS;
    sandbox_str_copy(risk_out, 16, "low");
    int max_rank = 0;
    int found_harmful = 0;

    for (int i = 0; i < event_count; i++) {
        const sandbox_event_t* ev = &events[i];

        if (sandbox_match_blacklist(policy, ev)) {
            *verdict_out = SANDBOX_VERDICT_HARMFUL;
            sandbox_str_copy(risk_out, 16, "critical");
            return 1;
        }

        if (sandbox_match_whitelist(policy, ev)) {
            continue;
        }

        for (int r = 0; r < effective_rules.rule_count; r++) {
            const sandbox_rule_t* rule = &effective_rules.rules[r];
            if (rule->trigger_event != ev->type) continue;
            if (rule->pattern[0] != 0 && !sandbox_str_prefix(ev->detail, rule->pattern))
                continue;

            int rank = sandbox_risk_rank(rule->risk_level);
            if (rank > max_rank) {
                max_rank = rank;
                sandbox_str_copy(risk_out, 16, rule->risk_level);
            }
            if (rule->is_harmful) {
                found_harmful = 1;
            }
            break;
        }
    }

    if (found_harmful) {
        *verdict_out = SANDBOX_VERDICT_HARMFUL;
    } else if (max_rank >= 2) {
        *verdict_out = SANDBOX_VERDICT_SUSPICIOUS;
    } else {
        *verdict_out = SANDBOX_VERDICT_HARMLESS;
    }

    return used_builtin ? 0 : 1;
}
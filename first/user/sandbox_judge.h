// sandbox_judge.h - 危害判定模块
#ifndef SANDBOX_JUDGE_H
#define SANDBOX_JUDGE_H

#include "sandbox.h"

// 危害规则 (单条)
typedef struct {
    sandbox_event_type_t trigger_event;
    char pattern[64];
    char risk_level[8];
    int is_harmful;
} sandbox_rule_t;

// 危害规则集
typedef struct {
    sandbox_rule_t rules[64];
    int rule_count;
} sandbox_ruleset_t;

// 危害判定: 对照规则集对行为事件流判定
// 返回: 1=判定完成, 0=规则集为空(使用内置最小规则集降级判定)
int sandbox_judge(const sandbox_event_t* events, int event_count,
                  const sandbox_ruleset_t* rules,
                  const sandbox_policy_t* policy,
                  sandbox_verdict_t* verdict_out, char* risk_out);

// 加载规则集 (失败时降级为内置最小规则集)
int sandbox_rules_load(const char* path, sandbox_ruleset_t* rules_out);

// 内置最小规则集
void sandbox_rules_builtin_minimal(sandbox_ruleset_t* rules_out);

#endif // SANDBOX_JUDGE_H
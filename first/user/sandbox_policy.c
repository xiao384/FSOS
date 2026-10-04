// sandbox_policy.c - 策略配置实现
#include "sandbox_policy.h"
#include "sandbox_audit.h"
#include "platform/permission.h"
#include "platform/platform.h"
#include <string.h>

static sandbox_policy_t g_policy_active;
static sandbox_policy_t g_policy_pending;
static int g_policy_loaded = 0;
static int g_test_in_progress = 0;

void sandbox_policy_default(sandbox_policy_t* policy_out) {
    if (!policy_out) return;
    memset(policy_out, 0, sizeof(*policy_out));
    policy_out->cpu_limit_percent = 25;
    policy_out->memory_limit_mb = 128;
    policy_out->disk_write_limit_mb = 50;
    policy_out->network_limit_kbps = 1024;
    policy_out->whitelist_count = 0;
    policy_out->blacklist_count = 0;
}

int sandbox_policy_validate(const sandbox_policy_t* policy, char* err_out, int err_size) {
    if (!policy) {
        sandbox_str_copy(err_out, err_size, "policy is null");
        return 0;
    }
    if (policy->cpu_limit_percent < 1 || policy->cpu_limit_percent > 100) {
        sandbox_str_copy(err_out, err_size, "cpu_limit out of range [1,100]");
        return 0;
    }
    if (policy->memory_limit_mb < 1 || policy->memory_limit_mb > 1024) {
        sandbox_str_copy(err_out, err_size, "memory_limit out of range [1,1024]");
        return 0;
    }
    if (policy->disk_write_limit_mb < 1 || policy->disk_write_limit_mb > 1024) {
        sandbox_str_copy(err_out, err_size, "disk_limit out of range [1,1024]");
        return 0;
    }
    if (policy->network_limit_kbps < 1 || policy->network_limit_kbps > 10240) {
        sandbox_str_copy(err_out, err_size, "network_limit out of range [1,10240]");
        return 0;
    }
    for (int i = 0; i < policy->whitelist_count; i++) {
        for (int j = 0; j < policy->blacklist_count; j++) {
            if (strncmp(policy->whitelist[i], policy->blacklist[j], 64) == 0) {
                sandbox_str_copy(err_out, err_size, "whitelist and blacklist overlap");
                return 0;
            }
        }
    }
    return 1;
}

int sandbox_policy_load(sandbox_policy_t* policy_out) {
    if (!policy_out) return 0;
    if (g_policy_loaded) {
        *policy_out = g_policy_active;
        return 1;
    }
    sandbox_policy_default(&g_policy_active);
    g_policy_loaded = 1;
    *policy_out = g_policy_active;
    return 1;
}

int sandbox_policy_save(const sandbox_policy_t* policy, const char* operator_name) {
    if (!policy || !operator_name) return 0;
    if (!permission_check(PERM_ADMIN)) return 0;

    char err[256];
    if (!sandbox_policy_validate(policy, err, sizeof(err))) return 0;

    if (g_test_in_progress) {
        g_policy_pending = *policy;
        return 1;
    }

    sandbox_policy_t old = g_policy_active;
    g_policy_active = *policy;

    char cfg[512];
    int n = 0;
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, "cpu=");
    char num[16];
    sandbox_itoa(policy->cpu_limit_percent, num);
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, num);
    cfg[n++] = '\n';
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, "memory=");
    sandbox_itoa(policy->memory_limit_mb, num);
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, num);
    cfg[n++] = '\n';
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, "disk=");
    sandbox_itoa(policy->disk_write_limit_mb, num);
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, num);
    cfg[n++] = '\n';
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, "network=");
    sandbox_itoa(policy->network_limit_kbps, num);
    n += sandbox_str_append(cfg + n, sizeof(cfg) - n, num);
    cfg[n++] = '\n';
    cfg[n] = 0;

    // 注意: platform_save_file 当前未实现 (恒返回 -1), 因此保存实际总会失败并回滚。
    // 策略在进程内仍随 g_policy_active 生效, 但不会持久化 —— 宁可明确失败,
    // 也不在未落盘的情况下对外宣称"已保存"。
    if (platform_save_file(SANDBOX_POLICY_FILE, cfg, n) != 0) {
        g_policy_active = old;
        return 0;
    }

    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_POLICY_CHANGE;
    sandbox_str_copy(ev.operator, sizeof(ev.operator), operator_name);
    sandbox_str_copy(ev.change_diff, sizeof(ev.change_diff), "policy updated");
    sandbox_audit_write(&ev);
    return 1;
}

void sandbox_policy_notify_test_done(void) {
    if (g_test_in_progress) {
        g_policy_active = g_policy_pending;
        g_test_in_progress = 0;
    }
}

void sandbox_policy_set_test_in_progress(int in_progress) {
    g_test_in_progress = in_progress;
    if (in_progress) {
        g_policy_pending = g_policy_active;
    }
}

// 辅助: 整数转字符串
void sandbox_itoa(uint32_t val, char* out) {
    if (!out) return;
    if (val == 0) { out[0] = '0'; out[1] = 0; return; }
    char tmp[12];
    int n = 0;
    while (val && n < 11) { tmp[n++] = '0' + (val % 10); val /= 10; }
    int i = 0;
    while (n) out[i++] = tmp[--n];
    out[i] = 0;
}
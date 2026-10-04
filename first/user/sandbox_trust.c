// sandbox_trust.c - 信任列表实现
#include "sandbox_trust.h"
#include "sandbox_audit.h"
#include "platform/permission.h"
#include "platform/platform.h"
#include <string.h>

static sandbox_trust_entry_t g_trust_list[SANDBOX_TRUST_MAX];
static int g_trust_count = 0;
static uint32_t g_trust_tick = 0;

int sandbox_trust_init(void) {
    g_trust_count = 0;
    return 1;
}

int sandbox_trust_match(const char* package_id) {
    if (!package_id) return 0;
    for (int i = 0; i < g_trust_count; i++) {
        if (strncmp(g_trust_list[i].package_id, package_id, 64) == 0) {
            return 1;
        }
    }
    return 0;
}

int sandbox_trust_query(sandbox_trust_entry_t* list_out, int max_count) {
    if (!list_out || max_count <= 0) return 0;
    int n = g_trust_count < max_count ? g_trust_count : max_count;
    for (int i = 0; i < n; i++) {
        list_out[i] = g_trust_list[i];
    }
    return n;
}

static int sandbox_trust_find(const char* package_id) {
    for (int i = 0; i < g_trust_count; i++) {
        if (strncmp(g_trust_list[i].package_id, package_id, 64) == 0) {
            return i;
        }
    }
    return -1;
}

static int sandbox_trust_persist(void) {
    // platform_save_file 当前未实现 (恒 -1): 信任列表只存在于内存, 此处返回 0 = 未持久化
    char buf[512];
    int n = 0;
    for (int i = 0; i < g_trust_count; i++) {
        sandbox_trust_entry_t* e = &g_trust_list[i];
        n += sandbox_str_append(buf + n, sizeof(buf) - n, e->package_id);
        buf[n++] = '|';
        buf[n++] = '0' + (char)e->source;
        buf[n++] = '|';
        char ts[16];
        sandbox_itoa(e->add_timestamp, ts);
        n += sandbox_str_append(buf + n, sizeof(buf) - n, ts);
        buf[n++] = '|';
        n += sandbox_str_append(buf + n, sizeof(buf) - n, e->operator);
        buf[n++] = '\n';
        if (n >= (int)sizeof(buf) - 64) break;
    }
    buf[n] = 0;
    return platform_save_file(SANDBOX_TRUST_FILE, buf, n) == 0 ? 1 : 0;
}

static int sandbox_trust_add_internal(const char* package_id,
                                       sandbox_trust_source_t source,
                                       const char* operator_name,
                                       int require_admin) {
    if (!package_id) return 0;
    if (require_admin && !permission_check(PERM_ADMIN)) return 0;
    if (sandbox_trust_find(package_id) >= 0) return 0;
    if (g_trust_count >= SANDBOX_TRUST_MAX) return 0;

    sandbox_trust_entry_t* e = &g_trust_list[g_trust_count++];
    sandbox_str_copy(e->package_id, sizeof(e->package_id), package_id);
    e->source = source;
    e->add_timestamp = ++g_trust_tick;
    sandbox_str_copy(e->operator, sizeof(e->operator), operator_name ? operator_name : "system");

    sandbox_trust_persist();

    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_TRUST_CHANGE;
    sandbox_str_copy(ev.operator, sizeof(ev.operator), e->operator);
    sandbox_str_copy(ev.target_software, sizeof(ev.target_software), package_id);
    sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "trust_add");
    sandbox_audit_write(&ev);
    return 1;
}

int sandbox_trust_add(const char* package_id, sandbox_trust_source_t source,
                      const char* operator_name) {
    return sandbox_trust_add_internal(package_id, source, operator_name, 1);
}

int sandbox_trust_remove(const char* package_id, const char* operator_name) {
    if (!package_id) return 0;
    if (!permission_check(PERM_ADMIN)) return 0;
    int idx = sandbox_trust_find(package_id);
    if (idx < 0) return 0;

    for (int i = idx; i < g_trust_count - 1; i++) {
        g_trust_list[i] = g_trust_list[i + 1];
    }
    g_trust_count--;

    sandbox_trust_persist();

    sandbox_audit_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SANDBOX_AUDIT_TRUST_CHANGE;
    sandbox_str_copy(ev.operator, sizeof(ev.operator), operator_name ? operator_name : "admin");
    sandbox_str_copy(ev.target_software, sizeof(ev.target_software), package_id);
    sandbox_str_copy(ev.decision_result, sizeof(ev.decision_result), "trust_remove");
    sandbox_audit_write(&ev);
    return 1;
}

int sandbox_trust_auto_add(const char* package_id) {
    return sandbox_trust_add_internal(package_id, SANDBOX_TRUST_AUTO, "system", 0);
}
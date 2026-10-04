// sandbox_audit.c - 审计日志实现
// 内存环形缓冲 + 文件追加持久化 (VFS 不可写时降级为仅内存)
#include "sandbox_audit.h"
#include "platform/platform.h"
#include "serial.h"
#include <string.h>

static sandbox_audit_event_t g_audit_ring[SANDBOX_AUDIT_RING_SIZE];
static int g_audit_head = 0;
static int g_audit_count = 0;
static int g_audit_persist_disabled = 0;
static uint32_t g_audit_tick = 0;

static uint32_t sandbox_audit_timestamp(void) {
    return ++g_audit_tick;
}

static const char* sandbox_audit_type_str(sandbox_audit_type_t t) {
    switch (t) {
        case SANDBOX_AUDIT_TEST:         return "TEST";
        case SANDBOX_AUDIT_ADMIT:        return "ADMIT";
        case SANDBOX_AUDIT_BYPASS:       return "BYPASS";
        case SANDBOX_AUDIT_TRUST_CHANGE: return "TRUST";
        case SANDBOX_AUDIT_POLICY_CHANGE:return "POLICY";
        default: return "UNK";
    }
}

int sandbox_audit_init(void) {
    g_audit_head = 0;
    g_audit_count = 0;
    g_audit_persist_disabled = 0;
    return 1;
}

int sandbox_audit_write(const sandbox_audit_event_t* event) {
    if (!event) return 0;

    sandbox_audit_event_t* slot = &g_audit_ring[g_audit_head];
    *slot = *event;
    if (slot->timestamp == 0) {
        slot->timestamp = sandbox_audit_timestamp();
    }

    g_audit_head = (g_audit_head + 1) % SANDBOX_AUDIT_RING_SIZE;
    if (g_audit_count < SANDBOX_AUDIT_RING_SIZE) g_audit_count++;

    if (!g_audit_persist_disabled) {
        char line[512];
        int n = 0;
        n += sandbox_str_append(line + n, sizeof(line) - n, sandbox_audit_type_str(event->type));
        line[n++] = '|';
        n += sandbox_str_append(line + n, sizeof(line) - n, event->operator);
        line[n++] = '|';
        n += sandbox_str_append(line + n, sizeof(line) - n, event->target_software);
        line[n++] = '|';
        n += sandbox_str_append(line + n, sizeof(line) - n, event->decision_result);
        line[n++] = '|';
        n += sandbox_str_append(line + n, sizeof(line) - n, event->test_verdict);
        line[n++] = '|';
        n += sandbox_str_append(line + n, sizeof(line) - n, event->bypass_reason);
        line[n++] = '\n';
        line[n] = 0;

        if (platform_save_file(SANDBOX_AUDIT_FILE, line, n) != 0) {
            g_audit_persist_disabled = 1;
            serial_debug_putc('!');
            serial_debug_putc('A');
        }
    }
    return 1;
}

int sandbox_audit_query(const sandbox_audit_filter_t* filter,
                        sandbox_audit_event_t* results_out, int max_count) {
    if (!filter || !results_out || max_count <= 0) return -1;
    int found = 0;
    int start = (g_audit_count < SANDBOX_AUDIT_RING_SIZE)
        ? 0
        : g_audit_head;
    for (int i = 0; i < g_audit_count && found < max_count; i++) {
        int idx = (start + i) % SANDBOX_AUDIT_RING_SIZE;
        const sandbox_audit_event_t* e = &g_audit_ring[idx];
        if (filter->time_start != 0 && e->timestamp < filter->time_start) continue;
        if (filter->time_end != 0 && e->timestamp > filter->time_end) continue;
        if (filter->operator_filter[0] != 0 &&
            strncmp(e->operator, filter->operator_filter, 32) != 0) continue;
        if (filter->software_filter[0] != 0 &&
            strncmp(e->target_software, filter->software_filter, 64) != 0) continue;
        results_out[found++] = *e;
    }
    return found;
}

// ============================================================
// 公共工具函数
// ============================================================
int sandbox_str_append(char* dst, int dst_size, const char* src) {
    if (!dst || dst_size <= 0 || !src) return 0;
    int n = 0;
    while (src[n] && n < dst_size - 1) {
        dst[n] = src[n];
        n++;
    }
    dst[n] = 0;
    return n;
}

void sandbox_str_copy(char* dst, int dst_size, const char* src) {
    if (!dst || dst_size <= 0) return;
    if (!src) { dst[0] = 0; return; }
    int n = 0;
    while (src[n] && n < dst_size - 1) {
        dst[n] = src[n];
        n++;
    }
    dst[n] = 0;
}

int sandbox_str_prefix(const char* str, const char* prefix) {
    if (!str || !prefix) return 0;
    int i = 0;
    while (prefix[i]) {
        if (str[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}
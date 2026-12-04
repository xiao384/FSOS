// diag_trace.c - K1-T4 跟踪缓冲: 1024 × 32B 静态环, 默认关闭。
#include "diag_trace.h"

extern uint32_t get_ticks(void);

typedef struct {
    uint32_t ts_us;
    uint16_t cpu;
    uint8_t  type;
    uint8_t  reserved;
    int32_t  pid;
    uint32_t reserved2;
    uint64_t arg1;
    uint64_t arg2;
} trace_record_t;

static trace_record_t g_ring[TRACE_RING];
static int      g_head;
static int      g_count;
static int      g_enabled;
static uint64_t g_overflow;

void trace_enable(int on) { g_enabled = on ? 1 : 0; }
int  trace_enabled(void) { return g_enabled; }

void trace_reset(void) {
    g_head = 0;
    g_count = 0;
    g_overflow = 0;
}

void trace_emit(uint8_t type, int32_t pid, uint64_t arg1, uint64_t arg2) {
    if (!g_enabled) return;
    trace_record_t rec;
    rec.ts_us = get_ticks() * 1000u;
    rec.cpu = 0;
    rec.type = type;
    rec.reserved = 0;
    rec.pid = pid;
    rec.reserved2 = 0;
    rec.arg1 = arg1;
    rec.arg2 = arg2;
    if (g_count < TRACE_RING) {
        g_ring[(g_head + g_count) % TRACE_RING] = rec;
        g_count++;
    } else {
        g_ring[g_head] = rec;
        g_head = (g_head + 1) % TRACE_RING;
        g_overflow++;
    }
}

uint64_t trace_overflow_count(void) { return g_overflow; }

static int append_str(char* out, size_t cap, int pos, const char* s) {
    while (s && *s && (size_t)pos + 1 < cap) out[pos++] = *s++;
    return pos;
}

static int append_u64(char* out, size_t cap, int pos, uint64_t v) {
    char tmp[24];
    int n = 0;
    if (!v) tmp[n++] = '0';
    while (v) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0 && (size_t)pos + 1 < cap) out[pos++] = tmp[--n];
    return pos;
}

static int format_line(char* out, size_t cap, const trace_record_t* rec) {
    int pos = 0;
    pos = append_u64(out, cap, pos, rec->ts_us);
    pos = append_str(out, cap, pos, " ");
    pos = append_u64(out, cap, pos, rec->cpu);
    pos = append_str(out, cap, pos, " ");
    pos = append_u64(out, cap, pos, (uint64_t)(uint32_t)rec->pid);
    pos = append_str(out, cap, pos, " ");
    pos = append_u64(out, cap, pos, rec->type);
    pos = append_str(out, cap, pos, " ");
    pos = append_u64(out, cap, pos, rec->arg1);
    pos = append_str(out, cap, pos, " ");
    pos = append_u64(out, cap, pos, rec->arg2);
    pos = append_str(out, cap, pos, "\n");
    return pos;
}

size_t trace_export(char* buf, size_t cap) {
    size_t need = 0;
    char line[96];
    for (int i = 0; i < g_count; i++) {
        const trace_record_t* rec = &g_ring[(g_head + i) % TRACE_RING];
        need += (size_t)format_line(line, sizeof line, rec);
    }
    if (!buf || cap < need + 1) return need + 1;
    size_t pos = 0;
    for (int i = 0; i < g_count; i++) {
        const trace_record_t* rec = &g_ring[(g_head + i) % TRACE_RING];
        int n = format_line(line, sizeof line, rec);
        for (int k = 0; k < n && pos + 1 < cap; k++) buf[pos++] = line[k];
    }
    buf[pos] = 0;
    return pos;
}
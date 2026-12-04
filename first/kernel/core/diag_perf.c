#include "diag_perf.h"

#include <stddef.h>

/* 32 槽 × (pid 4B + 8 计数 × 8B) = 2176B 静态 BSS (不分配堆)。 */
static int      g_pids[PERF_TASKS];
static uint64_t g_counts[PERF_TASKS][PERF_COUNT];
static int      g_used[PERF_TASKS];

static const char* const g_names[PERF_COUNT] = {
    "switches", "minflt", "majflt", "syscalls",
    "utime", "stime", "irq", "trace_overflow"
};

static int slot_for(int pid, int create) {
    int free_slot = -1;
    for (int i = 0; i < PERF_TASKS; i++) {
        if (g_used[i] && g_pids[i] == pid) return i;
        if (!g_used[i] && free_slot < 0) free_slot = i;
    }
    if (!create || free_slot < 0) return -1;
    g_used[free_slot] = 1;
    g_pids[free_slot] = pid;
    for (int k = 0; k < PERF_COUNT; k++) g_counts[free_slot][k] = 0;
    return free_slot;
}

void perf_task_init(int pid) {
    slot_for(pid, 1);
}

void perf_task_clear(int pid) {
    int slot = slot_for(pid, 0);
    if (slot < 0) return;
    for (int k = 0; k < PERF_COUNT; k++) g_counts[slot][k] = 0;
    g_used[slot] = 0;
    g_pids[slot] = -1;
}

void perf_account(int pid, perf_key_t key, uint64_t delta) {
    if ((unsigned)key >= PERF_COUNT || pid < 0) return;
    int slot = slot_for(pid, 1);
    if (slot < 0) return;
    g_counts[slot][key] += delta;
}

uint64_t perf_read(int pid, perf_key_t key) {
    if ((unsigned)key >= PERF_COUNT || pid < 0) return 0;
    int slot = slot_for(pid, 0);
    if (slot < 0) return 0;
    return g_counts[slot][key];
}

int perf_export(int pid, uint64_t* out, int count) {
    if (!out || count <= 0) return 0;
    int slot = slot_for(pid, 0);
    if (slot < 0) return 0;
    int n = count < PERF_COUNT ? count : PERF_COUNT;
    for (int i = 0; i < n; i++) out[i] = g_counts[slot][i];
    return n;
}

const char* perf_key_name(perf_key_t key) {
    if ((unsigned)key >= PERF_COUNT) return "unknown";
    return g_names[key];
}
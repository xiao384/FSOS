// mm_guard.c - K1-T3 内核栈守卫页: 栈下沿一页只读, 越界写触发 #PF。
#include "mm_guard.h"
#include "paging.h"

typedef struct {
    uint64_t va;
    uint32_t size;
    uint8_t  used;
} guard_slot_t;

static guard_slot_t g_slots[MM_GUARD_MAX];

int mm_guard_install(uint64_t stack_base, uint32_t stack_size, uint64_t* guard_va) {
    if (!stack_base || (stack_base & 0xFFFULL) || stack_size < 4096) return -1;
    uint64_t va = stack_base - 4096;
    int slot = -1;
    for (int i = 0; i < MM_GUARD_MAX; i++) {
        if (!g_slots[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;
    if (paging_map_4k(va, va, PG_PRESENT) != 0) return -1;
    g_slots[slot].va = va;
    g_slots[slot].size = 4096;
    g_slots[slot].used = 1;
    if (guard_va) *guard_va = va;
    return 0;
}

void mm_guard_release(uint64_t guard_va) {
    if (!guard_va) return;
    for (int i = 0; i < MM_GUARD_MAX; i++) {
        if (g_slots[i].used && g_slots[i].va == guard_va) {
            g_slots[i].used = 0;
            paging_set_4k_flags(guard_va, PG_PRESENT | PG_RW);
            return;
        }
    }
}

int mm_guard_hit(uint64_t addr) {
    for (int i = 0; i < MM_GUARD_MAX; i++) {
        if (g_slots[i].used && addr >= g_slots[i].va &&
            addr < g_slots[i].va + g_slots[i].size)
            return 1;
    }
    return 0;
}

int mm_guard_count(void) {
    int n = 0;
    for (int i = 0; i < MM_GUARD_MAX; i++) if (g_slots[i].used) n++;
    return n;
}
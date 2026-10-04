// glyph_cache.c - LRU 字形缓存实现 (gui_full_upgrade Phase 3)
//
// 哈希表 (线性探测) + LRU (时间戳计数器)。
// 池预分配 GLYPH_CACHE_CAPACITY 条目，无动态内存分配。
#include "glyph_cache.h"
#include <string.h>

#define MAX_CAPACITY GLYPH_CACHE_CAPACITY_LFB

typedef struct {
    uint32_t key;           // 0 = 空槽
    uint32_t last_used;     // LRU 时间戳
    uint8_t  bitmap[GLYPH_BITMAP_SIZE];
} cache_entry_t;

static cache_entry_t g_pool[MAX_CAPACITY];
static int    g_capacity   = GLYPH_CACHE_CAPACITY_8BPP;
static uint32_t g_clock    = 0;
static int    g_hits       = 0;
static int    g_misses     = 0;

static uint32_t make_key(uint32_t cp, int size, uint8_t fg) {
    return ((cp & 0xFFFF) << 16) | ((uint32_t)(size & 0xFF) << 8) | fg;
}

static int hash_slot(uint32_t key) {
    return (int)(key % (uint32_t)g_capacity);
}

void glyph_cache_init(int is_lfb) {
    g_capacity = is_lfb ? GLYPH_CACHE_CAPACITY_LFB : GLYPH_CACHE_CAPACITY_8BPP;
    g_clock = 0;
    g_hits = 0;
    g_misses = 0;
    memset(g_pool, 0, sizeof(g_pool));
}

const uint8_t* glyph_cache_get(uint32_t cp, int size, uint8_t fg) {
    uint32_t key = make_key(cp, size, fg);
    int start = hash_slot(key);
    for (int i = 0; i < g_capacity; i++) {
        int slot = (start + i) % g_capacity;
        if (g_pool[slot].key == key) {
            g_pool[slot].last_used = ++g_clock;
            g_hits++;
            return g_pool[slot].bitmap;
        }
        if (g_pool[slot].key == 0) break;  // 空槽, 未命中
    }
    g_misses++;
    return 0;
}

void glyph_cache_put(uint32_t cp, int size, uint8_t fg, const uint8_t* bitmap) {
    if (!bitmap) return;
    uint32_t key = make_key(cp, size, fg);
    if (key == 0) key = 1;  // 0 保留为空槽标记

    int start = hash_slot(key);
    int empty_slot = -1;
    int lru_slot = -1;
    uint32_t lru_time = 0xFFFFFFFF;

    for (int i = 0; i < g_capacity; i++) {
        int slot = (start + i) % g_capacity;
        if (g_pool[slot].key == key) {
            memcpy(g_pool[slot].bitmap, bitmap, GLYPH_BITMAP_SIZE);
            g_pool[slot].last_used = ++g_clock;
            return;
        }
        if (g_pool[slot].key == 0) {
            empty_slot = slot;
            break;
        }
        if (g_pool[slot].last_used < lru_time) {
            lru_time = g_pool[slot].last_used;
            lru_slot = slot;
        }
    }

    int target = (empty_slot >= 0) ? empty_slot : lru_slot;
    if (target < 0) return;
    g_pool[target].key = key;
    g_pool[target].last_used = ++g_clock;
    memcpy(g_pool[target].bitmap, bitmap, GLYPH_BITMAP_SIZE);
}

void glyph_cache_clear(void) {
    memset(g_pool, 0, sizeof(g_pool));
    g_clock = 0;
    g_hits = 0;
    g_misses = 0;
}

int glyph_cache_hits(void)   { return g_hits; }
int glyph_cache_misses(void) { return g_misses; }
int glyph_cache_entries(void) {
    int count = 0;
    for (int i = 0; i < g_capacity; i++)
        if (g_pool[i].key != 0) count++;
    return count;
}
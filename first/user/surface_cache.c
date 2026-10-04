// surface_cache.c - 静态表面缓存实现 (gui_full_upgrade Phase 5)
//
// LRU 哈希表 + 8bpp 空操作。池预分配，无动态内存。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.5
#include "surface_cache.h"
#include <string.h>

#define MAX_CAPACITY SURFACE_CACHE_CAPACITY_LFB
#define MAX_BITMAP_SIZE (32 * 32 * 4)  // 32x32 32bpp = 4KB max per entry

typedef struct {
    int      id;           // 0 = 空槽
    uint32_t geom_hash;   // 几何哈希
    uint32_t last_used;   // LRU 时间戳
    int      bitmap_size;
    uint8_t  bitmap[MAX_BITMAP_SIZE];
} surface_entry_t;

static surface_entry_t g_pool[MAX_CAPACITY];
static int    g_capacity   = 0;  // 8bpp = 0 (不启用)
static uint32_t g_clock    = 0;

static uint32_t geom_hash_calc(const rect_t* geom) {
    if (!geom) return 0;
    uint32_t h = (uint32_t)geom->x * 31;
    h ^= (uint32_t)geom->y * 37;
    h ^= (uint32_t)geom->w * 41;
    h ^= (uint32_t)geom->h * 43;
    return h;
}

void surface_cache_init(int is_lfb) {
    g_capacity = is_lfb ? SURFACE_CACHE_CAPACITY_LFB : SURFACE_CACHE_CAPACITY_8BPP;
    g_clock = 0;
    memset(g_pool, 0, sizeof(g_pool));
}

const uint8_t* surface_cache_get(int id, const rect_t* geom) {
    if (g_capacity == 0 || id <= 0) return 0;
    uint32_t gh = geom_hash_calc(geom);
    for (int i = 0; i < g_capacity; i++) {
        if (g_pool[i].id == id && g_pool[i].geom_hash == gh) {
            g_pool[i].last_used = ++g_clock;
            return g_pool[i].bitmap;
        }
    }
    return 0;
}

void surface_cache_put(int id, const rect_t* geom, const uint8_t* bitmap, int size) {
    if (g_capacity == 0 || id <= 0 || !bitmap || size <= 0) return;
    if (size > MAX_BITMAP_SIZE) size = MAX_BITMAP_SIZE;
    uint32_t gh = geom_hash_calc(geom);

    // 查找已有条目
    for (int i = 0; i < g_capacity; i++) {
        if (g_pool[i].id == id && g_pool[i].geom_hash == gh) {
            memcpy(g_pool[i].bitmap, bitmap, size);
            g_pool[i].bitmap_size = size;
            g_pool[i].last_used = ++g_clock;
            return;
        }
    }

    // 找空槽或 LRU 淘汰
    int target = -1;
    uint32_t lru_time = 0xFFFFFFFF;
    for (int i = 0; i < g_capacity; i++) {
        if (g_pool[i].id == 0) { target = i; break; }
        if (g_pool[i].last_used < lru_time) {
            lru_time = g_pool[i].last_used;
            target = i;
        }
    }
    if (target < 0) return;
    g_pool[target].id = id;
    g_pool[target].geom_hash = gh;
    g_pool[target].bitmap_size = size;
    g_pool[target].last_used = ++g_clock;
    memcpy(g_pool[target].bitmap, bitmap, size);
}

void surface_cache_invalidate(int id) {
    for (int i = 0; i < g_capacity; i++) {
        if (g_pool[i].id == id) g_pool[i].id = 0;
    }
}

void surface_cache_clear(void) {
    memset(g_pool, 0, sizeof(g_pool));
    g_clock = 0;
}

int surface_cache_entries(void) {
    int count = 0;
    for (int i = 0; i < g_capacity; i++)
        if (g_pool[i].id != 0) count++;
    return count;
}
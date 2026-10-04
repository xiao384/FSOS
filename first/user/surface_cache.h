// surface_cache.h - 静态表面缓存 (gui_full_upgrade Phase 5)
//
// 缓存静态窗口的合成位图，加速合成阶段。仅 LFB 启用 (8bpp 不启用节省内存)。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.5
#ifndef SURFACE_CACHE_H
#define SURFACE_CACHE_H

#include <stdint.h>
#include "compositor.h"  // rect_t

// ---- 容量配置 ----
#define SURFACE_CACHE_CAPACITY_LFB  4
#define SURFACE_CACHE_CAPACITY_8BPP 0   // 8bpp 不启用

// ---- 初始化 (按显示模式选择容量) ----
void surface_cache_init(int is_lfb);

// ---- 查询: 返回位图指针或 NULL (8bpp 恒返回 NULL) ----
const uint8_t* surface_cache_get(int id, const rect_t* geom);

// ---- 存入 (LRU 淘汰最旧) ----
void surface_cache_put(int id, const rect_t* geom, const uint8_t* bitmap, int size);

// ---- 失效单个条目 ----
void surface_cache_invalidate(int id);

// ---- 清空所有 ----
void surface_cache_clear(void);

// ---- 统计 ----
int surface_cache_entries(void);

#endif // SURFACE_CACHE_H
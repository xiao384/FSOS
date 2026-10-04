// glyph_cache.h - LRU 字形缓存 (gui_full_upgrade Phase 3)
//
// 缓存已渲染字形位图，加速重复文本绘制。键 = (cp<<16)|(size<<8)|fg。
// 容量: 256 条目 (8bpp) / 512 条目 (LFB)，位图 16x16 = 256 bytes/条目。
// 内存预算: 256 * 260 ≈ 64KB (8bpp) / 512 * 260 ≈ 128KB (LFB)。
#ifndef GLYPH_CACHE_H
#define GLYPH_CACHE_H

#include <stdint.h>

// ---- 容量配置 ----
#define GLYPH_CACHE_CAPACITY_8BPP  256
#define GLYPH_CACHE_CAPACITY_LFB   512
#define GLYPH_BITMAP_SIZE          256   // 16x16 bytes

// ---- 初始化 (按显示模式选择容量) ----
void glyph_cache_init(int is_lfb);

// ---- 查询: 返回位图指针或 NULL ----
const uint8_t* glyph_cache_get(uint32_t cp, int size, uint8_t fg);

// ---- 存入 (LRU 淘汰最旧) ----
void glyph_cache_put(uint32_t cp, int size, uint8_t fg, const uint8_t* bitmap);

// ---- 清空 (主题/模式切换时调用) ----
void glyph_cache_clear(void);

// ---- 统计 (调试/QEMU 验证用) ----
int glyph_cache_hits(void);
int glyph_cache_misses(void);
int glyph_cache_entries(void);

#endif // GLYPH_CACHE_H
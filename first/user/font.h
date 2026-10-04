// font.h - 统一字体接口 (gui_full_upgrade Phase 3)
//
// 委托 cjk_* 实现中英混排文本绘制；Glyph Cache 尚未接入绘制路径。
// 所有函数使用 snake_case，与 Theme API 风格一致。
#ifndef FONT_H
#define FONT_H

#include <stdint.h>

// Measure the same UI cells used by font_draw_text.
int font_measure_text(const char* s);
typedef struct { int advance, width, height, missing; } font_glyph_metrics_t;
int font_get_line_height(void);
int font_get_glyph_metrics(uint32_t cp, font_glyph_metrics_t* out);
uint32_t font_fallback(uint32_t cp);

// 绘制文本 (委托 cjk_ui_text)
void font_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg);

// 绘制文本 (透明背景, 委托 cjk_ui_text_over)
void font_draw_text_over(int x, int y, const char* s, uint8_t fg);

// 截断文本: 超过 max_w 像素则截断 + "…" (委托 cjk_ui_text_ellipsis)
int font_text_ellipsis(int x, int y, const char* s, int max_w, uint8_t fg, uint8_t bg);

// 截断文本 (透明背景, 委托 cjk_ui_text_ellipsis_over)
int font_text_ellipsis_over(int x, int y, const char* s, int max_w, uint8_t fg);

// 初始化字体子系统 (初始化 Glyph Cache)
void font_init(int is_lfb);

#endif // FONT_H

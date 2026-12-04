// font_stub.c - 字体查询占位实现 (chrome_browser_complete T2.6)
//
// 优先保证"查询不失败"; 字形光栅化以占位方块兜底 (真实光栅化复用 cjk)。
#include "font_stub.h"
#include <stddef.h>

static const char* g_faces[FONT_STUB_MAX_FACES] = {
    "fixed",
    "Helvetica",
    "Arial",
    "DejaVu Sans",
    "Noto Sans CJK SC",
    "WenQuanYi Zen Hei",
    "SimSun",
    "monospace"
};

static int g_font_stub_reset_mark;

int font_stub_list(char names[][64], int max) {
    if (!names || max <= 0) return 0;
    int n = FONT_STUB_MAX_FACES;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) {
        int j = 0;
        const char* s = g_faces[i];
        for (; s[j] && j < 63; j++) names[i][j] = s[j];
        names[i][j] = 0;
    }
    return n;
}

int font_stub_metrics(const char* name, int* ascent, int* descent, int* max_advance) {
    (void)name;
    if (ascent) *ascent = 12;
    if (descent) *descent = 4;
    if (max_advance) *max_advance = 8;
    return 0;
}

int font_stub_glyph(const char* name, uint32_t codepoint,
                    uint8_t* out_bitmap, int w, int h) {
    (void)name; (void)codepoint;
    if (!out_bitmap || w <= 0 || h <= 0) return -1;
    // 占位: 空心方块 (缺失字形降级, 保证可渲染而非失败)
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int border = (x == 0 || y == 0 || x == w - 1 || y == h - 1);
            out_bitmap[y * w + x] = border ? (uint8_t)0xFF : (uint8_t)0x00;
        }
    }
    return 0;
}

void font_stub_reset(void) {
    g_font_stub_reset_mark = 0;
}
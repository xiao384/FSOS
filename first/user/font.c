// font.c - 统一字体接口实现 (gui_full_upgrade Phase 3)
//
// 委托 cjk_* 函数族实现文本绘制；Glyph Cache 尚未接入绘制路径。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.3
#include "font.h"
#include "cjk.h"
#include "glyph_cache.h"
#include "theme_api.h"

void font_init(int is_lfb) {
    glyph_cache_init(is_lfb);
}

int font_measure_text(const char* s) {
    if (!s || !*s) return 0;
    return cjk_ui_text_w(s);
}

void font_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg) {
    if (!s || !*s) return;
    // Glyph Cache 集成: 当前委托 cjk_ui_text 直接绘制
    // (字形数据已在 cjk_font.h 预编译，缓存层供未来 Compositor 离屏渲染加速)
    cjk_ui_text(x, y, s, fg, bg);
}

void font_draw_text_over(int x, int y, const char* s, uint8_t fg) {
    if (!s || !*s) return;
    cjk_ui_text_over(x, y, s, fg);
}

int font_text_ellipsis(int x, int y, const char* s, int max_w, uint8_t fg, uint8_t bg) {
    if (!s || !*s) return 0;
    return cjk_ui_text_ellipsis(x, y, s, max_w, fg, bg);
}

int font_text_ellipsis_over(int x, int y, const char* s, int max_w, uint8_t fg) {
    if (!s || !*s) return 0;
    return cjk_ui_text_ellipsis_over(x, y, s, max_w, fg);
}
int font_get_line_height(void){return theme_get_font_h(FONT_TOKEN_BODY);}
uint32_t font_fallback(uint32_t cp){return cjk_has_glyph(cp)?cp:(cjk_is_cjk(cp)?0x25A1:'?');}
int font_get_glyph_metrics(uint32_t cp,font_glyph_metrics_t* out){
    if(!out)return -1;
    int h=font_get_line_height(),wide=cjk_is_cjk(cp);
    out->advance=out->width=wide?h:theme_get_font_w(FONT_TOKEN_ASCII);
    out->height=h;out->missing=!cjk_has_glyph(cp);return 0;
}

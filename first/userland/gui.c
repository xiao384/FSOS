// gui.c - FSOS 用户态 GUI 库实现 (Phase 2)
#include "gui.h"
#include "libc.h"

int gui_open(gui_ctx_t* c, int w, int h, const char* title) {
    memset(c, 0, sizeof(*c));
    c->win = -1;
    int64_t win = fsos_gui_create((uint32_t)w, (uint32_t)h, title);
    if (win < 0) return -1;
    c->win = (int)win;

    fsos_gui_info_t info;
    if (fsos_gui_info(win, &info) != 0) { gui_close(c); return -2; }
    c->surf   = (uint8_t*)(uintptr_t)info.surface_va;
    c->w      = info.width;
    c->h      = info.height;
    c->stride = info.stride;

    c->pal_ok = (fsos_gui_palette(&c->pal[0][0], 256) > 0) ? 1 : 0;
    return 0;
}

void gui_close(gui_ctx_t* c) {
    if (c->win >= 0) fsos_gui_destroy(c->win);
    c->win = -1;
}

int gui_rgb(gui_ctx_t* c, int r, int g, int b) {
    if (!c->pal_ok) return 7;                 // 回退: 任意索引
    int best = 0;
    long bestd = 1L << 30;
    for (int i = 0; i < 256; i++) {
        long dr = r - c->pal[i][0];
        long dg = g - c->pal[i][1];
        long db = b - c->pal[i][2];
        long d = dr * dr + dg * dg + db * db;
        if (d < bestd) { bestd = d; best = i; if (d == 0) break; }
    }
    return best;
}

void gui_pixel(gui_ctx_t* c, int x, int y, uint8_t col) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    c->surf[(uint32_t)y * (uint32_t)c->stride + (uint32_t)x] = col;
}
void gui_fill(gui_ctx_t* c, int x, int y, int w, int h, uint8_t col) {
    if (!c->surf || w <= 0 || h <= 0 || c->w <= 0 || c->h <= 0) return;
    // Clip once, before iterating. Besides avoiding a bounds check/function call
    // for every pixel, wide arithmetic keeps extreme/off-screen rectangles safe.
    int64_t right = (int64_t)x + w, bottom = (int64_t)y + h;
    if (right <= 0 || bottom <= 0 || x >= c->w || y >= c->h) return;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (right > c->w) right = c->w;
    if (bottom > c->h) bottom = c->h;
    for (int yy = y; yy < bottom; yy++)
        memset(c->surf + (uint64_t)yy * c->stride + x, col, (uint64_t)(right - x));
}
void gui_clear(gui_ctx_t* c, uint8_t col) { gui_fill(c, 0, 0, c->w, c->h, col); }
void gui_frame(gui_ctx_t* c, int x, int y, int w, int h, uint8_t col) {
    gui_fill(c, x, y, w, 1, col);
    gui_fill(c, x, y + h - 1, w, 1, col);
    gui_fill(c, x, y, 1, h, col);
    gui_fill(c, x + w - 1, y, 1, h, col);
}
void gui_text(gui_ctx_t* c, int x, int y, const char* s, uint8_t col) {
    fsos_gui_text(c->win, x, y, (uint32_t)col, s);
}
void gui_commit(gui_ctx_t* c) { fsos_gui_commit(c->win); }

int gui_poll(gui_ctx_t* c, fsos_gui_event_t* out, int max) {
    int64_t n = fsos_gui_poll(c->win, out, (uint32_t)max);
    return (n <= 0) ? 0 : (int)n;
}

int gui_resize(gui_ctx_t* c, int w, int h) {
    if (c->win < 0 || w <= 0 || h <= 0) return -1;
    if (w == c->w && h == c->h) return 0;
    if (fsos_gui_resize(c->win, w, h) != 0) return -1;
    c->w = w; c->h = h; c->stride = w;   // 行跨度=宽: 像素地址 surf[y*w + x]
    return 0;
}

void gui_delay_ms(int ms) {
    if (ms <= 0) return;
    fsos_nanosleep((uint64_t)ms * 1000000ULL);   // 阻塞睡眠: 让出 CPU, 而非忙等
}

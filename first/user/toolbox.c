// toolbox.c - FSOS 应用工具箱 (桌面"FSOS 应用"图标打开的系统软件架)
//
// 设计取舍:
//   - 与开始菜单区分: 开始菜单是"启动器"(搜索/最近文件/电源), 工具箱是纯"软件架",
//     一格一件系统自带软件, 一眼看全; 因此这里没有搜索框, 也不模仿 win 键样式。
//   - 软件清单复用开始菜单数据 (g_start), 只过滤掉"注销"(它不是软件), 单一数据源。
//   - 绘制/命中测试共用同一套几何推导 (base_x/base_y/anim_y/tile_rect), 避免"看得见点不到"。
#include "toolbox.h"
#include "window.h"      // WM_TASKBAR_Y, ACT_*
#include "vga.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "shell.h"       // draw_icon_big / desktop_topbar_h
#include "startmenu.h"   // g_start / g_nstart: 系统软件清单
#include "animation.h"
#include "kb.h"

// ==================== 状态 ====================
static int       g_target = 0;
static anim_id_t g_anim = ANIM_INVALID;
static int       g_sel = 0;

// ==================== 布局 ====================
// 三档尺寸: 紧凑 (矮屏/低分辨率, 如 640x480), 常规, 大屏 (>=1400 宽)。
// 目的: 面板在任何支持的分辨率下都能完整落在顶栏与 Dock 之间, 不越界。
#define TBX_MAX_COLS   6
#define TBX_MIN_COLS   3
#define TBX_SLIDE     22      // 展开/收起滑动距离
#define TBX_BASE_W    640
#define TBX_RAMP_W    960     // 640 -> 1600

// 连续档位 (P2.3): t = clamp((VGA_W-640)/960, 0, 1) 的 Q8 值。
// t=0 时逐项等于旧 compact 值, 因此 640x480 的 cols/rows/panel_w 不变。
typedef struct {
    int tile_w, tile_h, gap, icon, pad, title, foot;
} toolbox_metrics_t;

static int tbx_t_q8(void) {
    int t = (VGA_W - TBX_BASE_W) * 256 / TBX_RAMP_W;
    if (t < 0) t = 0;
    if (t > 256) t = 256;
    return t;
}

static int tbx_lerp(int base, int max, int t) {
    return base + (max - base) * t / 256;
}

static void toolbox_metrics(toolbox_metrics_t* m) {
    int t = tbx_t_q8();
    m->tile_w = tbx_lerp(84, 124, t);
    m->tile_h = tbx_lerp(64, 106, t);
    m->gap    = tbx_lerp(6, 12, t);
    m->icon   = tbx_lerp(26, 48, t);
    m->pad    = tbx_lerp(10, 16, t);
    m->title  = tbx_lerp(32, 44, t);
    m->foot   = tbx_lerp(22, 30, t);
}

static int tile_w(void)  { toolbox_metrics_t m; toolbox_metrics(&m); return m.tile_w; }
static int tile_h(void)  { toolbox_metrics_t m; toolbox_metrics(&m); return m.tile_h; }
static int gap_px(void)  { toolbox_metrics_t m; toolbox_metrics(&m); return m.gap; }
static int icon_sz(void) { toolbox_metrics_t m; toolbox_metrics(&m); return m.icon; }
static int pad_px(void)  { toolbox_metrics_t m; toolbox_metrics(&m); return m.pad; }
static int title_h(void) { toolbox_metrics_t m; toolbox_metrics(&m); return m.title; }
static int foot_h(void)  { toolbox_metrics_t m; toolbox_metrics(&m); return m.foot; }

// ==================== 软件清单 (复用开始菜单数据) ====================
static int g_idx[64];
static int g_cnt = -1;

static void ensure_index(void) {
    if (g_cnt >= 0) return;
    g_cnt = 0;
    for (int i = 0; i < g_nstart && g_cnt < (int)(sizeof(g_idx) / sizeof(g_idx[0])); i++)
        if (g_start[i].act != ACT_LOGOFF) g_idx[g_cnt++] = i;
}
static int count(void) { ensure_index(); return g_cnt; }
static const startmenu_entry_t* item(int i) { return &g_start[g_idx[i]]; }

// ==================== 几何 ====================
static int cols(void) {
    int c = (VGA_W - pad_px() * 2 - 16) / (tile_w() + gap_px());
    if (c > TBX_MAX_COLS) c = TBX_MAX_COLS;
    if (c < TBX_MIN_COLS) c = TBX_MIN_COLS;
    int n = count();
    if (n > 0 && c > n) c = n;
    return c;
}
static int rows(void) {
    int c = cols(), n = count();
    return n > 0 ? (n + c - 1) / c : 1;
}
static int panel_w(void) {
    int w = pad_px() * 2 + cols() * tile_w() + (cols() - 1) * gap_px();
    if (w > VGA_W - 16) w = VGA_W - 16;
    return w;
}
static int panel_h(void) {
    return title_h() + pad_px() + rows() * tile_h() + (rows() - 1) * gap_px() + foot_h();
}
static int base_x(void) { return (VGA_W - panel_w()) / 2; }
static int base_y(void) {
    int lo = desktop_topbar_h() + 8;
    int y  = desktop_topbar_h() + 40;
    int hi = WM_TASKBAR_Y - panel_h() - 12;
    if (hi < lo) hi = lo;
    if (y < lo) y = lo;
    if (y > hi) y = hi;
    return y;
}
static int prog(void) {
    if (g_anim == ANIM_INVALID) return g_target ? 1000 : 0;
    if (!anim_is_active(g_anim)) { g_anim = ANIM_INVALID; return g_target ? 1000 : 0; }
    return anim_get_progress(g_anim);
}
static int anim_y(void) {
    int p = prog();
    return base_y() - (g_target ? (1000 - p) : p) * TBX_SLIDE / 1000;
}
static void tile_rect(int i, int* rx, int* ry, int* rw, int* rh) {
    int c = cols();
    *rx = base_x() + pad_px() + (i % c) * (tile_w() + gap_px());
    *ry = anim_y() + title_h() + pad_px() + (i / c) * (tile_h() + gap_px());
    *rw = tile_w();
    *rh = tile_h();
}

// ==================== 生命周期 ====================
void toolbox_open(void) {
    if (g_target) return;
    g_target = 1; g_sel = 0;
    if (g_anim != ANIM_INVALID) anim_cancel(g_anim);
    g_anim = anim_create(ANIM_LAUNCHER_OPEN, theme_get_anim_duration(ANIM_MENU_T));
}
void toolbox_close(void) {
    if (!g_target) {                       // 已收起: 硬复位, 供会话重置复用
        if (g_anim != ANIM_INVALID) { anim_cancel(g_anim); g_anim = ANIM_INVALID; }
        return;
    }
    g_target = 0;
    if (g_anim != ANIM_INVALID) anim_cancel(g_anim);
    g_anim = anim_create(ANIM_LAUNCHER_CLOSE, theme_get_anim_duration(ANIM_MENU_T));
}
int toolbox_is_open(void) { return g_target; }
int toolbox_is_visible(void) { return g_target || (g_anim != ANIM_INVALID && anim_is_active(g_anim)); }
void toolbox_rect(int* x, int* y, int* w, int* h) {
    if (x) *x = base_x() - 4;
    if (y) *y = base_y() - TBX_SLIDE - 6;
    if (w) *w = panel_w() + 8;
    if (h) *h = panel_h() + TBX_SLIDE + 12;
}

// ==================== 绘制 ====================
// 数量文本: "N 件软件" (避免依赖 snprintf, 与工程内其他模块一致手写整数转换)
static void count_text(char* out, int n) {
    char num[8]; int ni = 0, k = 0;
    if (n <= 0) num[ni++] = '0';
    else while (n > 0) { num[ni++] = (char)('0' + n % 10); n /= 10; }
    while (ni > 0) out[k++] = num[--ni];
    const char* sfx = " 件软件";
    for (int i = 0; sfx[i]; i++) out[k++] = sfx[i];
    out[k] = 0;
}

void toolbox_draw(int mx, int my) {
    int x = base_x(), y = anim_y(), w = panel_w(), h = panel_h();
    int r = theme_get_radius(RADIUS_PANEL_T);
    int fh = theme_get_font_h(FONT_TOKEN_BODY);
    uint8_t bg     = theme_get_color_idx(COLOR_BG_MENU);
    uint8_t fg     = theme_get_color_idx(COLOR_FG);
    uint8_t soft   = theme_get_color_idx(COLOR_FG_SOFT);
    uint8_t hover  = theme_get_color_idx(COLOR_HOVER);
    uint8_t border = theme_get_color_idx(COLOR_BORDER);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    uint8_t asoft  = theme_get_color_idx(COLOR_ACCENT_SOFT);

    // 面板: 毛玻璃(可用时) + 半透明填充 + 阴影, 与侧边栏同一套观感
    int blur = theme_get_blur_radius();
    if (blur > 0) gfx_blur_rgb(x, y, x + w, y + h, blur);
    gfx_fill_round_idx(x + 3, y + 5, x + w + 3, y + h + 5, r, theme_get_color_idx(COLOR_SHADOW));
    if (gfx_is_lfb()) {
        uint8_t br, bgc, bb; gfx_idx_rgb(bg, &br, &bgc, &bb);
        int a = theme_get_surface_alpha(); if (a < 160) a = 160;
        gfx_fill_round_rgb_alpha(x, y, x + w - 1, y + h - 1, r, br, bgc, bb, a);
    } else {
        gfx_fill_round_idx(x, y, x + w - 1, y + h - 1, r, bg);
    }
    gfx_round_rect_idx(x, y, x + w - 1, y + h - 1, r, border);

    // ---- 标题栏: FSOS 图标 + "FSOS 应用" + "工具箱 · 系统软件" + 右侧 Esc 提示 ----
    int pad = pad_px(), th = title_h();
    int ico = tbx_lerp(20, 30, tbx_t_q8());
    draw_icon_big(16, x + pad, y + (th - ico) / 2, ico);
    int tx = x + pad + ico + 10;
    int ty = y + (th - fh) / 2;
    cjk_ui_text(tx, ty, "FSOS 应用", fg, bg);
    tx += cjk_ui_text_w("FSOS 应用") + 8;
    cjk_ui_text(tx, ty, "工具箱 · 系统软件", soft, bg);
    const char* esc = "Esc 收起";
    cjk_ui_text(x + w - pad - cjk_ui_text_w(esc), ty, esc, soft, bg);
    gfx_fill_idx(x + pad, y + th - 6, x + w - pad, y + th - 6, border);

    // ---- 软件网格: 一格一件, 单击即开 ----
    int n = count(), size = icon_sz();
    for (int i = 0; i < n; i++) {
        int rx, ry, rw, rh; tile_rect(i, &rx, &ry, &rw, &rh);
        int hv  = (mx >= rx && mx < rx + rw && my >= ry && my < ry + rh);
        int sel = (i == g_sel);
        uint8_t tb = bg;
        if (hv || sel) {
            tb = hv ? hover : asoft;
            gfx_fill_round_idx(rx, ry, rx + rw - 1, ry + rh - 1, 8, tb);
        }
        if (sel) gfx_round_rect_idx(rx, ry, rx + rw - 1, ry + rh - 1, 8, accent);
        draw_icon_big(item(i)->kind, rx + (rw - size) / 2, ry + 10, size);
        int ly = ry + 10 + size + 10;
        if (ly + fh > ry + rh) ly = ry + rh - fh - 4;
        int tw = cjk_ui_text_w(item(i)->label);
        if (tw > rw - 8) tw = rw - 8;
        cjk_ui_text_ellipsis(rx + (rw - tw) / 2, ly, item(i)->label, rw - 8, fg, tb);
    }

    // ---- 底栏: 操作说明 + 软件数量 ----
    int fh2 = foot_h();
    int fy = y + h - fh2;
    gfx_fill_idx(x + pad, fy, x + w - pad, fy, border);
    cjk_ui_text(x + pad, fy + (fh2 - fh) / 2,
                "单击图标打开 · 方向键选择 · Enter 启动", soft, bg);
    char cnt[24];
    count_text(cnt, n);
    cjk_ui_text(x + w - pad - cjk_ui_text_w(cnt), fy + (fh2 - fh) / 2, cnt, soft, bg);
}

// ==================== 交互 ====================
int toolbox_on_click(int mx, int my) {
    int x = base_x(), y = anim_y(), w = panel_w(), h = panel_h();
    if (mx < x || mx >= x + w || my < y || my >= y + h) return TOOLBOX_DISMISS;
    // 标题栏右侧的 "Esc 收起" 也当作收起按钮
    if (my < y + title_h() && mx >= x + w - 96) return TOOLBOX_DISMISS;
    int n = count();
    for (int i = 0; i < n; i++) {
        int rx, ry, rw, rh; tile_rect(i, &rx, &ry, &rw, &rh);
        if (mx >= rx && mx < rx + rw && my >= ry && my < ry + rh) { g_sel = i; return item(i)->act; }
    }
    return TOOLBOX_NONE;   // 面板内空白: 消费点击, 不关闭
}

int toolbox_on_key(int key, int mods) {
    (void)mods;
    int n = count();
    if (key == KEY_ESC) return TOOLBOX_DISMISS;
    if (n <= 0) return TOOLBOX_NONE;
    if (key == KEY_ENTER) return item(g_sel)->act;
    int c = cols();
    if (key == KEY_RIGHT || key == KEY_TAB)      g_sel = (g_sel + 1) % n;
    else if (key == KEY_LEFT)                    g_sel = (g_sel - 1 + n) % n;
    else if (key == KEY_DOWN)                    g_sel = (g_sel + c) % n;
    else if (key == KEY_UP)                      g_sel = (g_sel - c + n) % n;
    return TOOLBOX_NONE;
}

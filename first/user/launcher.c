// launcher.c - Launcher 实现 (gui_full_upgrade Phase 8)
//
// 三种形态: Spotlight 搜索 / Launchpad 全屏网格 / Start 开始菜单。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.8
#include "launcher.h"
#include "theme_api.h"
#include "gfx.h"
#include "vga.h"
#include "cjk.h"
#include "window.h"
#include "wm.h"
#include "animation.h"
#include "startmenu.h"
#include "compositor.h"
#include "kb.h"
#include "shell.h"       // desktop_topbar_h

// ---- 内部状态 ----
static int            g_open = 0;
static launcher_mode_t g_mode = LAUNCHER_SPOTLIGHT;
static anim_id_t      g_anim = ANIM_INVALID;
static char           g_search[64] = {0};
static int            g_search_len = 0;
static int            g_sel = 0;       // 选中索引
static int            g_result_count = 0;

// 结果集: 一次算好"可启动应用"的 g_app 索引表, 由计数 / 绘制 / 回车三处共用。
// 历史缺陷: refresh_results() 按 (!open || !minimized) 过滤, 而 draw_spotlight()
// 与 launcher_on_key() 的 Enter 分支只按搜索前缀各自重新枚举了一遍 —— 三套枚举
// 顺序不同, 于是高亮的那一行与回车实际启动的应用可能不是同一个。
// 现在统一走 g_results[], 单元格与索引不可能再错位。
#define LAUNCHER_MAX_RESULTS NAPP
static int g_results[LAUNCHER_MAX_RESULTS];

// 可启动 = 未打开, 或已打开但未最小化 (最小化的窗口代表"正在运行且已收起")
static int result_visible(int i) {
    return (!g_app[i].open || !g_app[i].minimized);
}

// 空搜索串匹配全部; 否则做简单前缀匹配
static int name_matches(int i) {
    if (g_search_len == 0) return 1;
    const char* name = g_app[i].name;
    for (int j = 0; j < g_search_len; j++) {
        if (!name[j] || name[j] != g_search[j]) return 0;
    }
    return 1;
}

static void refresh_results(void) {
    g_result_count = 0;
    for (int i = 0; i < NAPP; i++) {
        if (result_visible(i) && name_matches(i)) {
            g_results[g_result_count++] = i;   // 上限即 NAPP, 不可能溢出
        }
    }
    if (g_sel >= g_result_count) g_sel = g_result_count - 1;
    if (g_sel < 0) g_sel = 0;
}

void launcher_open(launcher_mode_t mode) {
    if (g_open && g_mode == mode) return;
    g_open = 1;
    g_mode = mode;
    g_search_len = 0;
    g_sel = 0;
    g_search[0] = 0;
    refresh_results();
    g_anim = anim_create(ANIM_LAUNCHER_OPEN, 200);
    compositor_invalidate_all();
}

void launcher_close(void) {
    if (!g_open) return;
    g_open = 0;
    g_anim = anim_create(ANIM_LAUNCHER_CLOSE, 200);
    compositor_invalidate_all();
}

int launcher_is_open(void) { return g_open; }
launcher_mode_t launcher_get_mode(void) { return g_mode; }

void launcher_on_mouse_move(int mx, int my) {
    (void)mx; (void)my;
}

// ---- Spotlight 绘制 ----
static void draw_spotlight(int mx, int my) {
    (void)mx; (void)my;
    int W = VGA_W, H = SCREEN_H;
    int box_w = W < 480 ? W - 20 : 400;
    int box_h = 48;
    int bx = (W - box_w) / 2;
    int by = H / 4;

    uint8_t bg = theme_get_color_idx(COLOR_BG_PANEL);
    uint8_t fg = theme_get_color_idx(COLOR_FG);
    uint8_t accent = theme_get_color_idx(COLOR_ACCENT);
    uint8_t r, g, b;
    gfx_idx_rgb(bg, &r, &g, &b);

    if (gfx_is_lfb()) {
        gfx_fill_round_rgb_alpha(bx, by, bx + box_w - 1, by + box_h - 1, 12, r, g, b, 230);
    } else {
        gfx_fill_round_idx(bx, by, bx + box_w - 1, by + box_h - 1, 12, bg);
    }

    // 搜索框文字
    int px = bx + 16;
    int py = by + (box_h - theme_get_font_h(FONT_TOKEN_BODY)) / 2;
    if (g_search_len > 0) {
        cjk_ui_text_over(px, py, g_search, fg);
    } else {
        cjk_ui_text_over(px, py, "Search...", theme_get_color_idx(COLOR_FG_SOFT));
    }

    // 结果列表
    int ry = by + box_h + 4;
    int rh = 24;
    for (int i = 0; i < g_result_count && i < 8; i++) {
        int yy = ry + i * rh;
        if (yy + rh > H - 40) break;
        if (i == g_sel) {
            gfx_fill_round_idx(bx, yy, bx + box_w - 1, yy + rh - 1, 6, theme_get_color_idx(COLOR_HOVER));
        }
        // 索引直接取自共享结果集 —— 与 refresh_results()/回车分支保证同一个枚举序
        int idx = g_results[i];
        cjk_ui_text_over(bx + 16, yy + (rh - 16) / 2, g_app[idx].name, fg);
    }
}

// ---- Launchpad 绘制 ----
static void draw_launchpad(int mx, int my) {
    (void)mx; (void)my;
    int W = VGA_W, H = SCREEN_H;

    // 全屏半透明背景
    if (gfx_is_lfb()) {
        gfx_fill_rgb_alpha(0, 0, W - 1, H - 1, 12, 12, 24, 200);
    } else {
        gfx_fill_idx(0, 0, W - 1, H - 1, COL_BLACK);
    }

    // 应用图标网格
    int cols = W >= 800 ? 6 : 4;
    int cell_w = W / cols;
    int cell_h = 80;
    int start_y = desktop_topbar_h() + 20;

    uint8_t fg = theme_get_color_idx(COLOR_FG);
    for (int i = 0; i < NAPP; i++) {
        int col = i % cols;
        int row = i / cols;
        int x = col * cell_w + cell_w / 2 - 20;
        int y = start_y + row * cell_h;
        if (y + cell_h > H - 60) break;
        // 图标占位
        gfx_fill_round_idx(x, y, x + 39, y + 39, 8, theme_get_color_idx(COLOR_BG_TITLE));
        // 标签
        int tw = cjk_ui_text_w(g_app[i].name);
        cjk_ui_text_over(x + 20 - tw / 2, y + 44, g_app[i].name, fg);
    }
}

// ---- Start 绘制 (委托 startmenu) ----
static void draw_start(int mx, int my) {
    startmenu_draw(mx, my);
}

void launcher_draw(int mx, int my) {
    if (!g_open) return;
    switch (g_mode) {
        case LAUNCHER_SPOTLIGHT: draw_spotlight(mx, my); break;
        case LAUNCHER_LAUNCHPAD: draw_launchpad(mx, my); break;
        case LAUNCHER_START:     draw_start(mx, my); break;
    }
}

int launcher_on_key(int key) {
    if (!g_open) return 0;
    int mods = kb_mods();

    if (key == KEY_ESC) {
        launcher_close();
        return 1;
    }

    if (g_mode == LAUNCHER_SPOTLIGHT) {
        if (key == KEY_ENTER && g_result_count > 0) {
            // 启动选中应用: 索引取自共享结果集, 与高亮行严格一一对应
            wm_launch_app(g_results[g_sel]);
            launcher_close();
            return 1;
        }
        // 方向键是 kb.h 的扩展码 KEY_UP/KEY_DOWN (0x1100/0x1101)。
        // 原实现比较 key == 0x48 / 0x50 (即 ASCII 'H' / 'P') 并测试一个无关的修饰位,
        // 结果是 Spotlight 的上下选择完全失效, 而按 H / P 反而会移动选择。
        if (key == KEY_UP) {
            if (g_sel > 0) g_sel--;
            return 1;
        }
        if (key == KEY_DOWN) {
            if (g_sel < g_result_count - 1) g_sel++;
            return 1;
        }
        // 可打印字符加入搜索
        if (key >= 0x20 && key < 0x7F && g_search_len < 63) {
            g_search[g_search_len++] = (char)key;
            g_search[g_search_len] = 0;
            g_sel = 0;
            refresh_results();
            return 1;
        }
        // Backspace
        if (key == KEY_BS && g_search_len > 0) {
            g_search[--g_search_len] = 0;
            g_sel = 0;
            refresh_results();
            return 1;
        }
    }

    if (g_mode == LAUNCHER_START) {
        return startmenu_on_key(key, mods);
    }

    return 0;
}

int launcher_on_click(int mx, int my) {
    if (!g_open) return 0;

    if (g_mode == LAUNCHER_LAUNCHPAD) {
        int W = VGA_W, H = SCREEN_H;
        int cols = W >= 800 ? 6 : 4;
        int cell_w = W / cols;
        int cell_h = 80;
        int start_y = desktop_topbar_h() + 20;
        for (int i = 0; i < NAPP; i++) {
            int col = i % cols;
            int row = i / cols;
            int x = col * cell_w + cell_w / 2 - 20;
            int y = start_y + row * cell_h;
            if (y + cell_h > H - 60) break;
            if (mx >= x && mx < x + 40 && my >= y && my < y + 40) {
                wm_launch_app(i);
                launcher_close();
                return 1;
            }
        }
        // 点击外部关闭
        launcher_close();
        return 1;
    }

    if (g_mode == LAUNCHER_START) {
        return startmenu_on_click(mx, my);
    }

    // Spotlight: 点击外部关闭
    launcher_close();
    return 1;
}
// win_snap.c - Window Snap 实现 (gui_full_upgrade Phase 4)
//
// 边缘触发: 左/右 8px → 半屏; 顶部 8px → 最大化; 四角 16px → 四分之一屏。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.4
#include "win_snap.h"
#include "theme_api.h"
#include "gfx.h"
#include "vga.h"
#include "shell.h"
#include "compositor.h"

#define SNAP_EDGE_THRESHOLD  8
#define SNAP_CORNER_THRESHOLD 16

static void snap_geom(snap_region_t region, int* x, int* y, int* w, int* h) {
    int topbar_h = desktop_topbar_h();
    int avail_y  = topbar_h;
    int avail_h  = WM_TASKBAR_Y - topbar_h;
    int half_w   = VGA_W / 2;
    int half_h   = avail_h / 2;

    switch (region) {
        case SNAP_LEFT_HALF:   *x = 0;          *y = avail_y; *w = half_w;       *h = avail_h;   break;
        case SNAP_RIGHT_HALF:  *x = half_w;     *y = avail_y; *w = VGA_W - half_w; *h = avail_h;   break;
        case SNAP_TOP_HALF:    *x = 0;          *y = avail_y; *w = VGA_W;        *h = avail_h;   break;
        case SNAP_QUARTER_TL:  *x = 0;          *y = avail_y; *w = half_w;       *h = half_h;   break;
        case SNAP_QUARTER_TR:  *x = half_w;     *y = avail_y; *w = VGA_W - half_w; *h = half_h;   break;
        case SNAP_QUARTER_BL:  *x = 0;          *y = avail_y + half_h; *w = half_w;       *h = avail_h - half_h; break;
        case SNAP_QUARTER_BR:  *x = half_w;     *y = avail_y + half_h; *w = VGA_W - half_w; *h = avail_h - half_h; break;
        default:               *x = 0;          *y = avail_y; *w = VGA_W;        *h = avail_h;   break;
    }
}

snap_region_t win_snap_on_drag(app_t* a, int mx, int my) {
    if (!a) return SNAP_NONE;
    int topbar_h = desktop_topbar_h();

    // 四角优先检测 (16px 触发区)
    if (mx < SNAP_CORNER_THRESHOLD && my < topbar_h + SNAP_CORNER_THRESHOLD)
        return SNAP_QUARTER_TL;
    if (mx > VGA_W - SNAP_CORNER_THRESHOLD && my < topbar_h + SNAP_CORNER_THRESHOLD)
        return SNAP_QUARTER_TR;
    if (mx < SNAP_CORNER_THRESHOLD && my > WM_TASKBAR_Y - SNAP_CORNER_THRESHOLD)
        return SNAP_QUARTER_BL;
    if (mx > VGA_W - SNAP_CORNER_THRESHOLD && my > WM_TASKBAR_Y - SNAP_CORNER_THRESHOLD)
        return SNAP_QUARTER_BR;

    // 顶部 → 最大化 (全屏)
    if (my < topbar_h + SNAP_EDGE_THRESHOLD)
        return SNAP_TOP_HALF;

    // 左/右边缘 → 半屏
    if (mx < SNAP_EDGE_THRESHOLD)
        return SNAP_LEFT_HALF;
    if (mx > VGA_W - SNAP_EDGE_THRESHOLD)
        return SNAP_RIGHT_HALF;

    return SNAP_NONE;
}

void win_snap_preview_draw(snap_region_t region) {
    if (region == SNAP_NONE) return;
    int x, y, w, h;
    snap_geom(region, &x, &y, &w, &h);

    uint32_t accent = theme_get_color(COLOR_ACCENT);
    uint8_t r = (accent >> 16) & 0xFF;
    uint8_t g = (accent >> 8) & 0xFF;
    uint8_t b = accent & 0xFF;

    if (gfx_is_lfb()) {
        gfx_fill_round_rgb_alpha(x, y, x + w - 1, y + h - 1, 12, r, g, b, 120);
    } else {
        gfx_fill_round_idx(x, y, x + w - 1, y + h - 1, 12, theme_get_color_idx(COLOR_ACCENT));
    }
    compositor_invalidate(x, y, w, h);
}

void win_snap_commit(app_t* a, snap_region_t region) {
    if (!a || region == SNAP_NONE) return;
    // 若当前已是任意特殊态, 先还原出普通几何, 再存入 snap 专用槽。
    // 这样 snap→max→还原、以及重复 snap, 都始终以最初普通几何为基准。
    if (a->geom_state != WM_GEOM_NORMAL) wm_restore_normal(a);
    a->ox = a->x; a->oy = a->y; a->ow = a->w; a->oh = a->h;
    snap_geom(region, &a->x, &a->y, &a->w, &a->h);
    a->snap_region = region;
    a->geom_state = WM_GEOM_SNAP;
    wm_sync_compat_flags(a);
    compositor_invalidate_all();
}

void win_snap_restore(app_t* a) {
    if (!a || a->geom_state != WM_GEOM_SNAP) return;
    wm_restore_normal(a);
    compositor_invalidate_all();
}
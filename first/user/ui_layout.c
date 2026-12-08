#include "ui_layout.h"

#define UI_BASE_W 640
#define UI_BASE_H 414

/* 基准比例表 (唯一来源): 640x480 下的宽/高百分比、边距与纵向定位。 */
static int slot_w_pct(int slot) {
    if (slot == 3) return 90;
    if (slot == 4 || slot == 5 || slot == 8) return 86;
    if (slot == 6) return 82;
    if (slot == 9) return 62;
    return 44;
}

static int slot_h_pct(int slot) {
    if (slot == 3) return 90;
    if (slot == 4 || slot == 5 || slot == 8) return 86;
    if (slot == 6) return 80;
    if (slot == 9) return 68;
    return 44;
}

static int slot_pad_x(int slot) { return slot == 3 ? 40 : 88; }
static int slot_pad_y(int slot) { return slot == 3 ? 48 : 78; }

/* -1 = 垂直居中; 其余为距工作区顶部的百分比。 */
static int slot_y_pct(int slot) {
    if (slot == 4) return 10;
    if (slot == 6) return 17;
    if (slot == 8) return 19;
    return -1;
}

void ui_metrics_compute(int screen_w, int screen_h, int topbar_h,
                        ui_metrics_t* out) {
    if (!out) return;
    out->screen_w = screen_w;
    out->screen_h = screen_h;
    out->work_x = 0;
    out->work_y = 0;
    out->work_w = screen_w;
    out->work_h = screen_h;   /* 调用方传入 WM_TASKBAR_Y */
    out->topbar_h = topbar_h;
    out->min_y = topbar_h + 8;
    out->margin = 16;
    out->bottom_margin = 10;
    int sx = out->work_w * 256 / UI_BASE_W;
    int sy = out->work_h * 256 / UI_BASE_H;
    out->scale_q8 = sx < sy ? sx : sy;
}

void wm_layout_window(int slot, const ui_metrics_t* m,
                      int* x, int* y, int* w, int* h) {
    if (!m || !x || !y || !w || !h) return;
    int ww = m->work_w * slot_w_pct(slot) / 100;
    int hh = m->work_h * slot_h_pct(slot) / 100;
    // 设置窗口 (slot 3): 大屏上按 macOS 系统设置的观感限制最大尺寸。
    // 上限取基准画布的 1.5 倍, 小屏 (640x480) 下 90% 仍低于上限, 冻结快照不变。
    if (slot == 3) {
        int cap_w = UI_BASE_W * 3 / 2;
        int cap_h = UI_BASE_H * 3 / 2;
        if (ww > cap_w) ww = cap_w;
        if (hh > cap_h) hh = cap_h;
    }
    int maxw = m->work_w - slot_pad_x(slot);
    int maxh = m->work_h - slot_pad_y(slot);
    if (ww > maxw) ww = maxw;
    if (hh > maxh) hh = maxh;

    int xx = m->work_x + (m->work_w - ww) / 2;
    int yy = m->work_y + (m->work_h - hh) / 2;
    int pct = slot_y_pct(slot);
    if (pct >= 0) yy = m->work_y + m->work_h * pct / 100;

    if (xx < m->margin) xx = m->margin;
    if (yy < m->min_y) yy = m->min_y;
    if (xx + ww > m->work_w - m->margin) xx = m->work_w - m->margin - ww;
    if (yy + hh > m->work_h - m->bottom_margin)
        yy = m->work_h - m->bottom_margin - hh;

    *x = xx;
    *y = yy;
    *w = ww;
    *h = hh;
}
void wm_layout_ring3(const ui_metrics_t* m, int slot, int req_w, int req_h,
                     int decor_h, int* x, int* y, int* client_w, int* client_h) {
    if (!m || !x || !y || !client_w || !client_h) return;
    int cw, ch;
    if (req_w == 0 || req_h == 0) {
        cw = m->work_w / 2;
        if (cw > 960) cw = 960;
        if (cw < m->work_w / 3) cw = m->work_w / 3;
        ch = cw * 5 / 8;
        int maxch = m->work_h - decor_h - 8;
        if (maxch > 0 && ch > maxch) ch = maxch;
        if (ch < 160 && maxch >= 160) ch = 160;
    } else {
        cw = req_w;
        ch = req_h;
    }
    *client_w = cw;
    *client_h = ch;
    *x = (60 + slot * 34) * m->scale_q8 / 256;
    *y = (40 + slot * 34) * m->scale_q8 / 256;
}
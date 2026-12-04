#ifndef UI_LAYOUT_H
#define UI_LAYOUT_H

/*
 * ui_layout - 工作区几何唯一来源 (display_ux_overhaul P2.1 / FR-UX-05)
 *
 * 内置窗口几何 = 基准比例 × 工作区 + 统一边距/钳制。
 * 640x480 (work=640x414) 下比例因子恒为 1，输出与 P0.1 冻结快照逐像素一致。
 * 不读取当前 g_app[]，重复调用结果不变 (幂等)。
 */

typedef struct {
    int screen_w;       /* 完整屏幕宽 */
    int screen_h;       /* 完整屏幕高 */
    int work_x;         /* 工作区左上角 (0) */
    int work_y;         /* 0 */
    int work_w;         /* = screen_w */
    int work_h;         /* = WM_TASKBAR_Y (Dock 之上的可用高) */
    int topbar_h;       /* desktop_topbar_h() */
    int min_y;          /* topbar_h + 8 */
    int margin;         /* 水平最小边距 16 */
    int bottom_margin;  /* 工作区底部边距 10 */
    int scale_q8;       /* min(work_w/640, work_h/414) * 256, Q8 */
} ui_metrics_t;

void ui_metrics_compute(int screen_w, int screen_h, int topbar_h,
                        ui_metrics_t* out);

/* 计算内置窗口 slot 的几何；slot 越界或参数为空时保持输出不变。 */
void wm_layout_window(int slot, const ui_metrics_t* m,
                      int* x, int* y, int* w, int* h);

/* ring3 客户区默认几何 + 级联位置 (P2.2)。
 * req_w/req_h 任一为 0 = 未指定: 宽取 min(work_w/2,960) 且 >= work_w/3,
 * 高 = 宽*5/8 并钳制到 maxch; 显式尺寸原样返回。
 * decor_h = 标题栏 + 上下内边距, 用于计算可用客户区高度。 */
void wm_layout_ring3(const ui_metrics_t* m, int slot, int req_w, int req_h,
                     int decor_h, int* x, int* y, int* client_w, int* client_h);

#endif
// window.h - FSOS 窗口管理器 (gui_framework Phase 3)
//
// 从 wm.c 拆分窗口状态机 + 生命周期 + 绘制 + 命中测试。
// app_t 回调契约保持不变 (draw/on_key/on_mouse/on_tick/on_rmouse)。
// 设计依据: .codeartsdoer/specs/gui_framework/design.md 2.1.3
#ifndef WINDOW_H
#define WINDOW_H

#include <stdint.h>
#include "vga.h"       // VGA_W, SCREEN_H, COL_*
#include "theme.h"     // THEME_SF, RADIUS_*
#include "animation.h" // T3.4: 窗口动画 (anim_id_t / anim_type_t)

// ---- 布局常量 (从 wm.c 迁移, 供 wm.c 与 window.c 共用) ----
#define WM_TASKBAR_H  theme_get_metric(METRIC_TASKBAR_HEIGHT)
#define WM_TASKBAR_Y  (SCREEN_H - WM_TASKBAR_H)
#define WM_TITLE_H    theme_get_metric(METRIC_TITLE_HEIGHT)

#define MAXAPP 17
#define NAPP   17

// ---- 特殊启动动作 ----
#define ACT_TERMINAL  (-2)
#define ACT_LOGOFF    (-3)
#define ACT_PYTHON    (-4)
#define ACT_CC        (-5)
#define ACT_JAVA      (-6)
#define ACT_POWEROFF  (-7)
#define ACT_START     (-8)
#define ACT_SEARCH    (-9)
#define ACT_TOOLBOX   (-10)   // 打开"FSOS 应用"工具箱 (系统软件架), 不弹开始菜单

// ---- Window Snap 区域 (gui_full_upgrade Phase 4) ----
typedef enum {
    SNAP_NONE = 0,
    SNAP_LEFT_HALF,
    SNAP_RIGHT_HALF,
    SNAP_TOP_HALF,
    SNAP_QUARTER_TL,
    SNAP_QUARTER_TR,
    SNAP_QUARTER_BL,
    SNAP_QUARTER_BR,
} snap_region_t;

// ---- 窗口几何状态 (统一状态机) ----
// 同一时刻窗口恰处于其中一种状态; 特殊状态各存自己的"进入前普通几何",
// 避免最大化与吸附共用一条恢复槽互相覆盖 (GUI_DESIGN_FOUNDATION.md:111)。
typedef enum {
    WM_GEOM_NORMAL = 0,   // 普通几何: 当前 x/y/w/h 即用户几何
    WM_GEOM_SNAP,         // 吸附态: 原几何存 snap_x/y/w/h (旧 ox..oh)
    WM_GEOM_MAXIMIZED,    // 最大化: 原几何存 restore_x/y/w/h
    WM_GEOM_FULLSCREEN,   // 全屏: 原几何存 restore_x/y/w/h (与最大化共用一条槽)
} wm_geom_state_t;

// app_t::on_key 返回值：1=消费事件，0=未消费，2=请求窗口管理器关闭当前应用。
#define GUI_KEY_CLOSE 2

// ---- 应用窗口结构体 (app_t 契约, 签名不变) ----
typedef struct {
    const char* name;
    int        x, y, w, h;
    int        open;
    int        minimized;
    int        maximized;
    int        ox, oy, ow, oh;   // 原"最大化前几何"——新状态机中作为 snap 专用槽
    int        z;
    void (*draw)(int x, int y, int w, int h);
    int  (*on_key)(int k);
    int  (*on_mouse)(int x, int y, int ldown);
    int  (*on_tick)(void);
    int  (*on_rmouse)(int mx, int my);
    int  (*on_wheel)(int delta);
    int  (*take_dirty)(int* x, int* y, int* w, int* h);
    snap_region_t snap_region;   // Phase 4: Window Snap 状态 (默认 SNAP_NONE)
    // ---- 新增字段放在末尾: 保持上面位置初始化器 (g_app[]) 的兼容性 ----
    int        fullscreen;       // 兼容字段: geom_state==WM_GEOM_FULLSCREEN
    int        rx, ry, rw, rh;   // 最大化/全屏态的原普通几何 (与 snap 的 ox..oh 分离)
    wm_geom_state_t geom_state;  // 统一状态; NORMAL 时 x/y/w/h 即用户几何
} app_t;

// ---- 命中类型 ----
typedef enum {
    HT_NONE   = -1,
    HT_CLOSE  = 0,
    HT_MAX    = 1,
    HT_MIN    = 2,
    HT_TITLE  = 3,
    HT_CLIENT = 4,
    HT_RESIZE_LEFT=8, HT_RESIZE_RIGHT=16, HT_RESIZE_TOP=32, HT_RESIZE_BOTTOM=64,
} hit_kind_t;

// ---- 缩放光标形态 (window_startup_fix T1) ----
typedef enum {
    CURSOR_ARROW = 0,
    CURSOR_RESIZE_H,           // 水平双向 (左/右边缘)
    CURSOR_RESIZE_V,           // 垂直双向 (上/下边缘)
    CURSOR_RESIZE_DIAG_NW_SE,  // 对角 (左上/右下)
    CURSOR_RESIZE_DIAG_NE_SW,  // 对角 (右上/左下)
} cursor_kind_t;

// 边缘悬停命中查询 (纯只读): 返回最高 z 序可缩放窗口下标并写出 edges 位掩码;
// 未命中或命中不可缩放区返回 -1 且 *edges=0; edges==NULL 直接返回 -1。
int wm_hit_resize(int mx, int my, int* edges);

// 边缘位掩码 -> 光标形态 (无方向回落 CURSOR_ARROW)
cursor_kind_t cursor_kind_for_edges(int edges);

// 光标形态单例状态机 (越界 kind 回落 CURSOR_ARROW)
void wm_cursor_set_kind(cursor_kind_t kind);
cursor_kind_t wm_cursor_get(void);
void wm_cursor_reset(void);
void wm_cursor_update(int mx, int my);  // 内部调 wm_hit_resize + cursor_kind_for_edges

// 按形态绘制鼠标光标 (热点: 箭头在尖端, 缩放形态在中心)
void wm_cursor_draw(int x, int y, cursor_kind_t kind);

// 光标外接框 (含 1px 描边, 覆盖所有形态最大值), 供脏区失效与绘制同源复用
void wm_cursor_bounds(int px, int py, int* x, int* y, int* w, int* h);

void wm_constrain(app_t* a);
void wm_resize(app_t* a, int edges, int x, int y);
// ---- 统一几何状态机 (GUI_DESIGN_FOUNDATION.md:139 下一步任务) ----
void wm_toggle_maximize(app_t* a);
void wm_toggle_fullscreen(app_t* a);
void wm_restore_normal(app_t* a);          // 从任意特殊状态还原普通几何
void wm_sync_compat_flags(app_t* a);       // geom_state -> maximized/fullscreen 兼容字段
wm_geom_state_t wm_window_state(const app_t* a);
void wm_focus_top(void);

// ==================== 全局状态访问器 ====================
// g_maxz, g_focus, g_drag 从 wm.c 迁移至 window.c 内部静态

int  wm_get_focus(void);
void wm_set_focus(int idx);
int  wm_get_maxz(void);
void wm_set_maxz(int z);
int  wm_next_z(void);           // ++g_maxz, 返回新值
int  wm_get_drag(void);
void wm_set_drag(int idx);
int  wm_get_dox(void);
int  wm_get_doy(void);
void wm_set_drag_offset(int dox, int doy);

// ==================== 窗口绘制与命中测试 ====================

// 绘制单个窗口 (focused=1 聚焦样式)
void wm_draw_window(app_t* a, int focused);

// 命中窗口子区域. *what: HT_CLOSE/HT_MAX/HT_MIN/HT_TITLE/HT_CLIENT
// 返回 1 命中, 0 未命中 (*what=HT_NONE)
int  wm_hit_test(app_t* a, int mx, int my, int* what);

// 圆角矩形命中判定 (供其他模块复用)
int  wm_round_rect_hit(int mx, int my, int x, int y, int w, int h, int r);

// 窗口按钮 x 坐标，从左到右 (btn: 0=close, 1=min, 2=max/restore)
int  wm_win_btn_x(app_t* a, int btn);

// ==================== 窗口动画状态机 (T3.4/T3.5) ====================

// 开始窗口几何动画 (记录起止几何, 由 anim_create 驱动)。
// 返回 anim_id; ANIM_INVALID 表示动画禁用或池满, 调用方应即时切换几何。
anim_id_t wm_window_anim_begin(app_t* a, anim_type_t type, int to_x, int to_y, int to_w, int to_h);

// 获取窗口当前帧几何 (动画中为插值几何, 否则返回 a->x/y/w/h)
void wm_window_anim_get_geom(app_t* a, int* x, int* y, int* w, int* h);

// 查询窗口是否有活跃动画
int  wm_window_anim_active(app_t* a);

// 每帧推进: 动画完成时执行待定动作 (最小化), 并清除动画标记
void wm_window_anim_tick(void);
void wm_window_anim_cancel(app_t* a);

// ==================== g_app 数组 (定义在 wm.c, extern 供 window.c 访问) ====================
extern app_t g_app[NAPP];

// 请求关闭窗口 (含关闭动画); 供内核图形服务器 sysgui 关闭 ring3 客户端窗口
void wm_close_app(int idx);

#endif // WINDOW_H

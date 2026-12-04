// taskbar.h - FSOS 任务栏 (gui_framework Phase 5)
//
// 从 wm.c 拆分: 任务栏绘制 + RTC 时钟 + 运行中应用列表。
// 设计依据: .codeartsdoer/specs/gui_framework/design.md 2.1.6
#ifndef FSOS_TASKBAR_H
#define FSOS_TASKBAR_H

#include "window.h"    // WM_TASKBAR_Y, NAPP, app_t

// ==================== 任务栏接口 ====================

void taskbar_init(void);
void taskbar_feedback(int action);
/* Advance hover/tooltip state even when the desktop has no paint pending. */
int taskbar_update(int mx, int my);
/* Consume the union of previous/current pixels affected by a state change. */
int taskbar_take_dirty(int* x, int* y, int* w, int* h);
void taskbar_draw(int mx, int my);

// 返回任务栏固定入口命中的动作；-1 表示未命中。
int taskbar_hit_action(int mx, int my);

// 获取任务栏矩形区域 (供 workarea 计算)
void taskbar_get_rect(int* x, int* y, int* w, int* h);

// T4: 获取放大后 Dock 完整区域并集矩形 (供脏区覆盖)
void taskbar_get_magnify_rect(int* x, int* y, int* w, int* h);

// T4: 查询当前是否有图标处于放大态 (含 HELD 持续态)
int taskbar_get_magnify_active(void);

// T5: 清空放大状态机至 BASE 态 (供会话重置调用)
void taskbar_session_reset(void);

/* Built-in pins are persisted; dynamically assigned process slots are not. */
#define ACT_DOCK_PREV (-20)
#define ACT_DOCK_NEXT (-21)
enum { DOCK_CMD_NONE, DOCK_CMD_LAUNCH, DOCK_CMD_MINIMIZE, DOCK_CMD_CLOSE,
       DOCK_CMD_CHANGED, DOCK_CMD_SAVE_FAILED, DOCK_CMD_UNPIN };
int taskbar_is_pinned(int app);
int taskbar_pin(int app, int pinned); /* 0 success, -1 invalid/write failed */
int taskbar_move(int app, int direction);
int taskbar_scroll(int direction);
int taskbar_item_rect(int action, int* x, int* y, int* w, int* h);
int taskbar_context_open(int mx, int my);
int taskbar_context_is_open(void);
void taskbar_context_close(void);
void taskbar_context_draw(int mx, int my);
/* For LAUNCH the output is an action; MINIMIZE/CLOSE output a live app ID. */
int taskbar_context_mouse(int mx, int my, int* app);
int taskbar_context_key(int key, int* app);

// dock_macos_enhance: 返回 1 = 图标可见且中心坐标已写出; 0 = 图标不可见, 调用方回退默认落点
int taskbar_item_center(int action, int* cx, int* cy);

// dock_macos_enhance Phase 2 预留: Dock 自动隐藏 (Q3 默认不纳入本期), 本期均为空实现
void taskbar_autohide_set_enabled(int enabled);
int  taskbar_autohide_get_enabled(void);
int  taskbar_autohide_is_hidden(void);
void taskbar_autohide_tick(int mx, int my);

// ==================== RTC 接口 (从 wm.c 公开) ====================

void rtc_update(void);

extern int rtc_h, rtc_m, rtc_s, rtc_ok;
extern int rtc_y, rtc_mo, rtc_d;

// ==================== 状态 (定义在 wm.c, extern 供 taskbar.c) ====================

extern int g_start_open;

#endif // FSOS_TASKBAR_H

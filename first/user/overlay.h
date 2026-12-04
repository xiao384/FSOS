// overlay.h - 桌面浮层互斥仲裁 (window_startup_fix T4)
// 收敛开始菜单 / 上下文菜单 / 工具箱三者的互斥逻辑到唯一出口,
// 保证"同时至多 1 类可见"。被 wm.c 的 Win 键 / 右键 / 启动动作 / 菜单收起调用。
#ifndef OVERLAY_H
#define OVERLAY_H

typedef enum {
    OVERLAY_NONE = 0,
    OVERLAY_START,     // 开始菜单
    OVERLAY_CTX,       // 桌面上下文菜单
    OVERLAY_TOOLBOX,   // FSOS 应用工具箱
} overlay_kind_t;

// 当前可见浮层数量 (0..3)
int overlay_visible_count(void);

// 统一互斥出口: 关闭除 keep 外全部浮层, 并置 g_force_redraw=1。幂等。
void overlay_close_except(overlay_kind_t keep);

#endif // OVERLAY_H
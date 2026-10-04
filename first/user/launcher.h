// launcher.h - Launcher 模块 (gui_full_upgrade Phase 8)
//
// 集成 Spotlight 搜索 + Launchpad 全屏网格 + Start 开始菜单三种形态。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.8
#ifndef LAUNCHER_H
#define LAUNCHER_H

// ---- Launcher 形态 ----
typedef enum {
    LAUNCHER_SPOTLIGHT = 0,
    LAUNCHER_LAUNCHPAD,
    LAUNCHER_START,
} launcher_mode_t;

// 打开 Launcher (指定形态)
void launcher_open(launcher_mode_t mode);

// 关闭 Launcher
void launcher_close(void);

// 查询 Launcher 是否展开
int  launcher_is_open(void);

// 获取当前形态
launcher_mode_t launcher_get_mode(void);

// 绘制 Launcher
void launcher_draw(int mx, int my);

// 键盘事件处理 (返回 1=消费, 0=未消费)
int  launcher_on_key(int key);

// 点击事件处理 (返回 1=消费, 0=未消费)
int  launcher_on_click(int mx, int my);

// 鼠标移动处理
void launcher_on_mouse_move(int mx, int my);

#endif // LAUNCHER_H
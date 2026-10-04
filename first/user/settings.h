// settings.h - 系统设置 (gui_full_upgrade Phase 14)
//
// macOS System Settings 风格: Sidebar + Content 布局。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.14
#ifndef SETTINGS_H
#define SETTINGS_H

// 打开设置窗口
void settings_open(void);
void settings_apply_preferences(void);

// 关闭设置窗口
void settings_close(void);

// 查询设置窗口是否打开
int  settings_is_open(void);

// 绘制设置窗口
void settings_draw(int x, int y, int w, int h);

// 键盘事件处理
int  settings_on_key(int key);

// 鼠标事件处理
int  settings_on_mouse(int mx, int my, int ldown);

#endif // SETTINGS_H
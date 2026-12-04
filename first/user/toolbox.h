// toolbox.h - FSOS 应用工具箱 (桌面"FSOS 应用"图标打开的系统软件架)
//
// 与开始菜单 (startmenu.c) 的分工:
//   - 开始菜单 = 启动器: 搜索框 + 最近文件 + 注销/关机 (win 键习惯, 居中大面板)
//   - 工具箱   = 软件架: 一格一件系统自带软件, 无搜索框, 单击即开
// 入口: 桌面"FSOS 应用"图标 (ACT_TOOLBOX); 交互: Esc / 点击面板外收起。
#ifndef TOOLBOX_H
#define TOOLBOX_H

// 命中/按键返回码 (与 act 共用同一通道, 特殊码沿用负数区)
#define TOOLBOX_NONE    (-1100)   // 面板内空操作: 事件已消费, 不产生动作
#define TOOLBOX_DISMISS (-1101)   // 收起面板

void toolbox_open(void);
void toolbox_close(void);      // 收起 (已收起时硬复位, 不播动画)
int  toolbox_is_open(void);    // 目标状态 (事件分发用)
int  toolbox_is_visible(void); // 目标或动画中 (绘制用)
void toolbox_draw(int mx, int my);
int  toolbox_on_click(int mx, int my);   // TOOLBOX_NONE / TOOLBOX_DISMISS / act
int  toolbox_on_key(int key, int mods);
void toolbox_rect(int* x, int* y, int* w, int* h);   // 面板外接矩形 (含滑入动画余量)

#endif // TOOLBOX_H

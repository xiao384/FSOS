// taskmgr.h - 任务管理器 (进程列表 + 性能 + 启动项审查 + 结束进程)
#ifndef TASKMGR_H
#define TASKMGR_H

// 从主界面 [K] 进入
void taskmgr_run(void);
void taskmgr_open(void);
void taskmgr_draw(int x,int y,int w,int h);
int taskmgr_key(int key);
int taskmgr_on_mouse(int x,int y,int down);
int taskmgr_tick(void);

// T7: 启动项审查 — 返回 g_app[] 中 open 槽位数
int taskmgr_startup_count(void);
// T7: 判定槽位 i 是否异常 (minimized / 几何越界 / 内置项 >1)
int taskmgr_startup_abnormal(int i);

#endif // TASKMGR_H

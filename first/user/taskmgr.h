// taskmgr.h - 任务管理器 (进程列表 + 性能 + 结束进程)
#ifndef TASKMGR_H
#define TASKMGR_H

// 从主界面 [K] 进入
void taskmgr_run(void);
void taskmgr_open(void);
void taskmgr_draw(int x,int y,int w,int h);
int taskmgr_key(int key);
int taskmgr_on_mouse(int x,int y,int down);
int taskmgr_tick(void);

#endif // TASKMGR_H

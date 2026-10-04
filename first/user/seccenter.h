// seccenter.h - 安全中心 (用户/权限 + 数据加密 + 审计 + 配置 一体化面板)
#ifndef SECCENTER_H
#define SECCENTER_H
void seccenter_open(void);
void seccenter_draw(int x, int y, int w, int h);
int  seccenter_key(int k);
int  seccenter_on_mouse(int x, int y, int down);
int  seccenter_tick(void);
#endif // SECCENTER_H

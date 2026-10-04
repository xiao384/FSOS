// syslogview.h - 系统日志查看器 (监控/稳定性可视化)
#ifndef SYSLOGVIEW_H
#define SYSLOGVIEW_H
void syslogview_open(void);
void syslogview_draw(int x, int y, int w, int h);
int  syslogview_key(int k);
int  syslogview_on_mouse(int x, int y, int down);
int  syslogview_tick(void);
#endif // SYSLOGVIEW_H

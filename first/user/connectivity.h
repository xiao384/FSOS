#ifndef FSOS_CONNECTIVITY_H
#define FSOS_CONNECTIVITY_H

// 连通性面板视图: 网络分类内含"有线/无线"子视图, 蓝牙独立视图。
// 保持既有 Settings 调用约定, 仅把布尔蓝牙参数扩展为视图枚举。
enum {
    CONN_VIEW_WIRED     = 0,   // 网络 - 有线
    CONN_VIEW_WIRELESS  = 1,   // 网络 - 无线
    CONN_VIEW_BLUETOOTH = 2    // 蓝牙
};

void connectivity_open(void);
void connectivity_draw(int view,int x,int y,int w,int h);
int  connectivity_key(int view,int key);
int  connectivity_mouse(int view,int x,int y);
// Drives nonblocking Bluetooth / wireless work and reports visible status changes.
int  connectivity_tick(void);

#endif
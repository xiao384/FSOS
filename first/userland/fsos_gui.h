// fsos_gui.h - FSOS 图形服务器 ABI (Phase 2: ring3 应用 <-> 内核窗口服务器)
//
// 模型 (与真实桌面系统一致的"共享表面 + 提交 + 事件"):
//   1) fsos_gui_create(w, h, title): 内核创建一个窗口, 分配一块 8bpp 调色板索引
//      表面 (shared surface), 并把它映射进调用进程的地址空间;
//   2) 客户端直接往表面里画 (无逐像素系统调用, 快);
//   3) fsos_gui_commit(win): 通知内核把该表面合成到屏幕 (由 WM 完成);
//   4) fsos_gui_poll(win, buf, max): 取出内核转发的键盘/鼠标/关闭事件。
//
// 表面像素为调色板索引 (8bpp), 与内核 gfx_*_idx 一致; 客户端可用
// fsos_gui_palette() 取回 256 色 RGB 表, 自行做 RGB->索引映射。
//
// 本头文件同时被内核侧 user/sysgui.c 包含 (共享事件/信息结构布局), 修改需谨慎。
#ifndef FSOS_GUI_H
#define FSOS_GUI_H

#include <stdint.h>
#include "fsos_syscall.h"

// ---- 系统调用号 (与 kernel/core/syscall.h 一一对应) ----
#define FSOS_SYS_GUI_CREATE  16U  // gui_create(w,h,title)   -> win id (>=0) 或负错误
#define FSOS_SYS_GUI_COMMIT  17U  // gui_commit(win)         -> 0
#define FSOS_SYS_GUI_POLL    18U  // gui_poll(win,buf,max)   -> 事件数 (0=无)
#define FSOS_SYS_GUI_INFO    19U  // gui_info(win,out)       -> 0
#define FSOS_SYS_GUI_DESTROY 20U  // gui_destroy(win)        -> 0
#define FSOS_SYS_GUI_PALETTE 21U  // gui_palette(rgb,count)  -> 复制的项数
#define FSOS_SYS_GUI_TEXT    22U  // gui_text(win,x,y,color,str) -> 0 (内核字体渲染透明文本)
#define FSOS_SYS_GUI_RESIZE  26U  // gui_resize(win,w,h)       -> 0 (重分配客户区表面)

// ---- 事件类型 ----
enum {
    FSOS_EV_NONE = 0,
    FSOS_EV_KEY,         // a=键码
    FSOS_EV_MOUSE_DOWN,  // a=x, b=y (客户区坐标), c=1
    FSOS_EV_MOUSE_MOVE,  // a=x, b=y
    FSOS_EV_MOUSE_UP,    // a=x, b=y, c=0
    FSOS_EV_CLOSE,       // 窗口被 WM 关闭, 客户端应退出
    FSOS_EV_RESIZE,      // a=新客户区宽, b=新客户区高 (窗口最大化/拖动缩放/贴靠后)
};
typedef struct {
    uint32_t type;
    int32_t  a;
    int32_t  b;
    int32_t  c;
} fsos_gui_event_t;

// ---- 窗口信息 (create 后通过 gui_info 获取) ----
typedef struct {
    int32_t  win;
    int32_t  width;       // 客户区宽 (= 有效绘制宽)
    int32_t  height;      // 客户区高
    int32_t  stride;      // 表面行跨度 (像素); 像素地址 = surf[y*stride + x]
    uint64_t surface_va;  // 表面在本进程中的可写地址
    int32_t  client_x;    // 客户区在屏幕上的位置 (参考)
    int32_t  client_y;
    int32_t  focused;     // 1=当前聚焦
} fsos_gui_info_t;

// ---- 内联封装 ----
static inline int64_t fsos_gui_create(uint32_t w, uint32_t h, const char* title) {
    return fsos_syscall3(FSOS_SYS_GUI_CREATE, (int64_t)w, (int64_t)h, FSOS_PTR(title));
}
static inline int64_t fsos_gui_commit(int64_t win) {
    return fsos_syscall1(FSOS_SYS_GUI_COMMIT, win);
}
static inline int64_t fsos_gui_poll(int64_t win, fsos_gui_event_t* buf, uint32_t max) {
    return fsos_syscall3(FSOS_SYS_GUI_POLL, win, FSOS_PTR(buf), (int64_t)max);
}
static inline int64_t fsos_gui_info(int64_t win, fsos_gui_info_t* out) {
    return fsos_syscall2(FSOS_SYS_GUI_INFO, win, FSOS_PTR(out));
}
static inline int64_t fsos_gui_destroy(int64_t win) {
    return fsos_syscall1(FSOS_SYS_GUI_DESTROY, win);
}
// 重分配窗口客户区表面为新尺寸 (内核重分配+重映射同一 VA, 客户端指针不变)
static inline int64_t fsos_gui_resize(int64_t win, int32_t w, int32_t h) {
    return fsos_syscall3(FSOS_SYS_GUI_RESIZE, win, (int64_t)w, (int64_t)h);
}
// 取回调色板: rgb 指向 count*3 字节 (r,g,b) 的缓冲
static inline int64_t fsos_gui_palette(uint8_t* rgb, uint32_t count) {
    return fsos_syscall2(FSOS_SYS_GUI_PALETTE, FSOS_PTR(rgb), (int64_t)count);
}
// 用内核字体在表面上渲染透明文本 (只写字形像素)
static inline int64_t fsos_gui_text(int64_t win, int32_t x, int32_t y, uint32_t color, const char* s) {
    return fsos_syscall5(FSOS_SYS_GUI_TEXT, win, (int64_t)x, (int64_t)y, (int64_t)color, FSOS_PTR(s));
}

#endif // FSOS_GUI_H

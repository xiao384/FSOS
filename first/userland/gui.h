// gui.h - FSOS 用户态 GUI 库 (Phase 2)
//
// 在 fsos_gui.h 的原始系统调用之上提供最小绘图/事件封装: 客户端直接写共享表面
// (无逐像素 syscall), 文本经内核字体渲染 (SYS_GUI_TEXT)。
#ifndef FSOS_GUI_LIB_H
#define FSOS_GUI_LIB_H

#include "fsos_gui.h"

typedef struct {
    int      win;
    uint8_t* surf;      // 表面基址 (8bpp 调色板索引)
    int      w, h;      // 客户区尺寸
    int      stride;    // 行跨度 (像素): 像素地址 = surf[y*stride + x]
    uint8_t  pal[256][3];
    int      pal_ok;
} gui_ctx_t;

// 创建窗口: 成功返回 0, 负值失败 (无空闲槽位/参数越界)
int  gui_open(gui_ctx_t* c, int w, int h, const char* title);
void gui_close(gui_ctx_t* c);

// RGB -> 最近调色板索引 (加载调色板后使用)
int  gui_rgb(gui_ctx_t* c, int r, int g, int b);

// 绘图 (直接写表面, 不产生系统调用)
void gui_clear(gui_ctx_t* c, uint8_t col);
void gui_pixel(gui_ctx_t* c, int x, int y, uint8_t col);
void gui_fill(gui_ctx_t* c, int x, int y, int w, int h, uint8_t col);
void gui_frame(gui_ctx_t* c, int x, int y, int w, int h, uint8_t col);
void gui_text(gui_ctx_t* c, int x, int y, const char* s, uint8_t col);

// 提交合成 / 取事件
void gui_commit(gui_ctx_t* c);
int  gui_poll(gui_ctx_t* c, fsos_gui_event_t* out, int max);

// 重分配客户区表面为新尺寸 (窗口最大化/缩放后由事件驱动); 成功返回 0, 失败 -1
int  gui_resize(gui_ctx_t* c, int w, int h);

// 阻塞延时 (毫秒); 非正值直接返回, 睡眠期间让出 CPU。
void gui_delay_ms(int ms);

#endif // FSOS_GUI_LIB_H

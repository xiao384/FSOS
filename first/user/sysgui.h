// sysgui.h - 内核侧图形服务器 (Phase 2)
//
// 职责: 管理 ring3 客户端的窗口 (共享表面 + 事件队列), 并把它们接入既有 WM
// (g_app 槽位), 使每个 ring3 窗口都拥有真实的标题栏/拖动/焦点/关闭按钮。
#ifndef SYSGUI_H
#define SYSGUI_H
#include <stdint.h>

#define SYSGUI_MAX_WINDOWS 4     // ring3 窗口数上限 (对应 WM 外部槽位)
#define SYSGUI_FIRST_APP   13    // g_app[] 中第一个外部窗口槽位的下标

void sysgui_init(void);

// 由 WM 调用: 按名称派生一个 ring3 用户进程 (迁移后的 App 经此启动, 而非内核内置)。
// 实现见 kernel/core/kernel.c (持有内嵌 ELF)。
void kernel_spawn_userland(const char* name);

// ---- 系统调用实现 (kernel/core/syscall.c 调用) ----
int sysgui_create(uint32_t w, uint32_t h, const char* title, uint64_t* out_va, int32_t* out_win);
int sysgui_commit(int32_t win);
void sysgui_flush_commits(void); // WM calls every frame before deciding whether to repaint
int sysgui_resize(int32_t win, int w, int h);   // 重分配客户区表面 (ring3 客户端经 syscall 调用)
// WM geometry updates retain the latest size even when the input queue is
// full. Poll delivers it after older queued input and before newer input.
// P1B.3 (A08): 返回 0=通知已受理 / -1=窗口无效 / -2=入队失败。WM 仅在 0 时提交记忆值。
int  sysgui_notify_resize(int slot, int w, int h);
int sysgui_poll(int32_t win, void* evbuf, uint32_t max_events);
int sysgui_info(int32_t win, void* info_out);
int sysgui_destroy(int32_t win);
int sysgui_palette(void* rgb_out, uint32_t count);
int sysgui_text(int32_t win, int32_t x, int32_t y, uint32_t color, const char* s);
// 测试用: 经服务器把合成事件入队到调用方拥有的窗口 (验证事件路由管线)
int sysgui_inject(int32_t win, int32_t type, int32_t a, int32_t b, int32_t c);

// ---- WM 集成 (wm.c 的槽位回调调用) ----
void sysgui_slot_draw(int slot, int x, int y, int w, int h);
int  sysgui_slot_key(int slot, int k);
int  sysgui_slot_mouse(int slot, int x, int y, int down);
void sysgui_on_wm_closed(int slot);   // WM 关闭该槽位窗口时通知客户端
void sysgui_tick_all(void);           // 每秒调用: 清理已死进程的窗口

#endif // SYSGUI_H

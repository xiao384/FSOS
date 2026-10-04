// sysgui.c - 内核侧图形服务器实现 (Phase 2)
//
// 见 sysgui.h。核心数据结构: 每个 ring3 窗口拥有一块"共享表面"(8bpp 索引),
// 由内核堆分配 (恒等映射, 内核可直接读) 并映射进客户端地址空间 (PG_USER|PG_RW,
// 刻意不带 PG_OWNED —— 这样客户端进程销毁时页表回收不会误释放内核堆缓冲)。
#include "sysgui.h"
#include "../userland/fsos_gui.h"
#include "window.h"     // app_t / g_app / WM_TITLE_H / wm_set_focus / wm_next_z
#include "paging.h"     // paging_map_4k
#include "kheap.h"      // kmalloc
#include "sched.h"      // sched_current_pid / sched_is_dead
#include "gfx.h"        // gfx_pixel_idx / gfx_idx_rgb / gfx_clip_intersects
#include "theme_api.h"  // theme_get_color_idx / theme_get_metric
#include "kb.h"         // KEY_ESC (转发给客户端)
#include "kutil.h"
#include "syslog.h"
#include "boot/uefi/font8x8.h"   // g_font8x8: 内置 8x8 字体 (与 WM/终端一致)

#define EVQ_LEN         32
#define SURF_MAX_W      320
#define SURF_MAX_H      200
#define SURF_STRIDE_PX  SURF_MAX_W          // 表面行跨度固定为最大宽 (类似真实 FB)
#define SURF_BYTES      (SURF_MAX_W * SURF_MAX_H)

// 客户端表面的固定映射基址 (见 paging.h)
#ifndef USER_SURFACE_BASE
#define USER_SURFACE_BASE 0x24000000ULL
#endif
#define SURF_MAP_VA(slot) (USER_SURFACE_BASE + (uint64_t)(slot) * 0x20000ULL)

typedef struct {
    int      used;
    int      pid;              // 拥有者进程
    int      w, h;             // 客户区尺寸
    uint8_t* surf;             // 内核侧表面指针 (恒等映射 => 可直接映射给用户)
    uint64_t surf_va;          // 客户端侧表面地址
    int      mapped_bytes;     // 已映射字节 (幂等)
    int      dirty;            // 需要合成
    int      closed;           // WM 已请求关闭
    int      client_x, client_y;   // 客户区屏幕原点 (draw 时记录, 用于鼠标换算)
    fsos_gui_event_t evq[EVQ_LEN];
    int      evh, evt;         // 环形队列 head/tail
} sg_win_t;

static sg_win_t g_wins[SYSGUI_MAX_WINDOWS];

void sysgui_init(void) {
    for (int i = 0; i < SYSGUI_MAX_WINDOWS; i++) {
        g_wins[i].used = 0;
        g_wins[i].surf = 0;
        g_wins[i].mapped_bytes = 0;
    }
}

// 为槽位分配表面缓冲 (固定 SURF_BYTES, 4KB 对齐; 只需分配一次)
static uint8_t* sg_surface(int slot) {
    if (g_wins[slot].surf) return g_wins[slot].surf;
    uintptr_t raw = (uintptr_t)kmalloc(SURF_BYTES + 0x1000);
    if (!raw) return 0;
    uint8_t* p = (uint8_t*)((raw + 0xFFF) & ~(uintptr_t)0xFFF);
    ((uintptr_t*)p)[-1] = raw;            // 记录原始指针
    g_wins[slot].surf = p;
    return p;
}

// 把表面映射进调用者 (当前 CR3) 的地址空间; 幂等
static int sg_map_surface(int slot) {
    sg_win_t* w = &g_wins[slot];
    if (w->mapped_bytes > 0) return 0;
    uint8_t* s = sg_surface(slot);
    if (!s) return -1;
    uint64_t va = SURF_MAP_VA(slot);
    // 注意: 不带 PG_OWNED —— 该内存来自内核堆, 不能由页表回收器释放
    for (int off = 0; off < SURF_BYTES; off += 0x1000) {
        if (paging_map_4k(va + (uint64_t)off, (uint64_t)(uintptr_t)(s + off),
                          PG_USER | PG_RW) != 0)
            return -1;
    }
    w->mapped_bytes = SURF_BYTES;
    return 0;
}

static void sg_push(int slot, uint32_t type, int32_t a, int32_t b, int32_t c) {
    sg_win_t* w = &g_wins[slot];
    int next = (w->evt + 1) % EVQ_LEN;
    if (next == w->evh) return;            // 满: 丢弃最旧策略可后续增强, 这里直接丢
    w->evq[w->evt].type = type;
    w->evq[w->evt].a = a;
    w->evq[w->evt].b = b;
    w->evq[w->evt].c = c;
    w->evt = next;
}

static int sg_alive(sg_win_t* w) {
    return w->used && w->pid > 0 && !sched_is_dead(w->pid);
}

// 释放槽位 (不触碰 WM 窗口)
static void sg_release(int slot) {
    sg_win_t* w = &g_wins[slot];
    w->used = 0;
    w->pid = 0;
    w->dirty = 0;
    w->closed = 0;
    w->evh = w->evt = 0;
    w->mapped_bytes = 0;   // 映射随进程页表回收; 下次 create 重新映射
}

// ============================================================
// 系统调用实现
// ============================================================
int sysgui_create(uint32_t w, uint32_t h, const char* title, uint64_t* out_va, int32_t* out_win) {
    if (w == 0 || h == 0 || w > SURF_MAX_W || h > SURF_MAX_H) return -1;
    int slot = -1;
    for (int i = 0; i < SYSGUI_MAX_WINDOWS; i++) {
        if (!g_wins[i].used) { slot = i; break; }
        if (!sg_alive(&g_wins[i])) {        // 拥有者已死: 回收
            g_app[SYSGUI_FIRST_APP + i].open = 0;
            sg_release(i);
            slot = i; break;
        }
    }
    if (slot < 0) return -1;

    sg_win_t* ww = &g_wins[slot];
    ww->pid = sched_current_pid();
    ww->w = (int)w;
    ww->h = (int)h;
    ww->evh = ww->evt = 0;
    ww->closed = 0;
    ww->used = 1;

    uint8_t* s = sg_surface(slot);
    if (!s) { sg_release(slot); return -1; }
    for (int i = 0; i < SURF_BYTES; i++) s[i] = 0;   // 清空

    if (sg_map_surface(slot) != 0) { sg_release(slot); return -1; }
    ww->surf_va = SURF_MAP_VA(slot);

    // ---- 接入 WM: 把该槽位注册为一个真实窗口 (标题栏/拖动/焦点/关闭均免费获得) ----
    int idx = SYSGUI_FIRST_APP + slot;
    app_t* a = &g_app[idx];
    a->w = (int)w + 20;                        // 客户区两侧各留 10px
    a->h = (int)h + WM_TITLE_H + 16;           // 上 8px 下 8px + 标题栏
    a->x = 60 + slot * 34;
    a->y = 40 + slot * 34;
    a->ox = a->x; a->oy = a->y; a->ow = a->w; a->oh = a->h;
    a->minimized = 0; a->maximized = 0;
    static char title_buf[SYSGUI_MAX_WINDOWS][32];
    k_strncpy(title_buf[slot], title ? title : "ring3 app", 31);
    a->name = title_buf[slot];
    wm_constrain(a);
    a->open = 1;
    a->z = wm_next_z();
    wm_set_focus(idx);

    if (out_va) *out_va = ww->surf_va;
    if (out_win) *out_win = slot;
    syslog(SYSLOG_INFO, "sysgui: window %d created by pid %d (%dx%d)", slot, ww->pid, w, h);
    return 0;
}

int sysgui_commit(int32_t win) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS) return -1;
    sg_win_t* w = &g_wins[win];
    if (!sg_alive(w) || w->pid != sched_current_pid()) return -1;
    if (w->closed) return -1;          // 窗口已被 WM 关闭
    w->dirty = 1;
    return 0;
}

int sysgui_poll(int32_t win, void* evbuf, uint32_t max_events) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS) return -1;
    sg_win_t* w = &g_wins[win];
    if (!sg_alive(w) || w->pid != sched_current_pid()) return -1;
    fsos_gui_event_t* out = (fsos_gui_event_t*)evbuf;
    uint32_t n = 0;
    while (n < max_events && w->evh != w->evt) {
        out[n++] = w->evq[w->evh];
        w->evh = (w->evh + 1) % EVQ_LEN;
    }
    if (w->closed && n == 0) return 0;
    return (int)n;
}

int sysgui_info(int32_t win, void* info_out) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS || !info_out) return -1;
    sg_win_t* w = &g_wins[win];
    if (w->pid != sched_current_pid()) return -1;
    fsos_gui_info_t* info = (fsos_gui_info_t*)info_out;
    int idx = SYSGUI_FIRST_APP + win;
    info->win = win;
    info->width = w->w;
    info->height = w->h;
    info->stride = SURF_STRIDE_PX;
    info->surface_va = w->surf_va;
    info->client_x = g_app[idx].x + 10;
    info->client_y = g_app[idx].y + WM_TITLE_H + 8;
    info->focused = (wm_get_focus() == idx) ? 1 : 0;
    return 0;
}

int sysgui_destroy(int32_t win) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS) return -1;
    if (g_wins[win].pid != sched_current_pid()) return -1;
    sg_release(win);
    wm_close_app(SYSGUI_FIRST_APP + win);
    return 0;
}

int sysgui_palette(void* rgb_out, uint32_t count) {
    if (!rgb_out) return -1;
    uint8_t* p = (uint8_t*)rgb_out;
    if (count > 256) count = 256;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t r, g, b;
        gfx_idx_rgb((uint8_t)i, &r, &g, &b);
        p[i * 3 + 0] = r;
        p[i * 3 + 1] = g;
        p[i * 3 + 2] = b;
    }
    return (int)count;
}

// 用内核 8x8 字体在客户端表面上渲染透明文本 (只写字形像素, 保留背景)
int sysgui_text(int32_t win, int32_t x, int32_t y, uint32_t color, const char* s) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS || !s) return -1;
    sg_win_t* w = &g_wins[win];
    if (!sg_alive(w) || w->pid != sched_current_pid() || !w->surf) return -1;
    const uint8_t* font = (const uint8_t*)g_font8x8;
    int cx = x;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 0x20) { cx += 8; continue; }
        if (ch >= 128) ch = '?';
        const uint8_t* gl = font + (uint32_t)(ch - 0x20) * 8;
        // font8x8.h: 每字节一列, bit0 = 最上 (与 wm.c text2x 一致)
        for (int col = 0; col < 8; col++) {
            uint8_t bits = gl[col];
            for (int row = 0; row < 8; row++) {
                if (!((bits >> row) & 1)) continue;
                int px = cx + col, py = y + row;
                if (px < 0 || py < 0 || px >= w->w || py >= w->h) continue;
                w->surf[(uint32_t)py * SURF_STRIDE_PX + (uint32_t)px] = (uint8_t)color;
            }
        }
        cx += 8;
    }
    return 0;
}

// 测试用: 把合成事件入队到调用方拥有的窗口, 验证"WM/输入 -> 服务器 -> 客户端 poll"管线
int sysgui_inject(int32_t win, int32_t type, int32_t a, int32_t b, int32_t c) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS) return -1;
    sg_win_t* w = &g_wins[win];
    if (!sg_alive(w) || w->pid != sched_current_pid()) return -1;   // 只许入队到自己的窗口
    if (type == FSOS_EV_KEY)        return sysgui_slot_key(win, a);
    if (type == FSOS_EV_MOUSE_DOWN) return sysgui_slot_mouse(win, a, b, 1);
    if (type == FSOS_EV_MOUSE_MOVE || type == FSOS_EV_MOUSE_UP)
        return sysgui_slot_mouse(win, a, b, 0);
    return -1;
}

// ============================================================
// WM 集成
// ============================================================
static int g_first_draw[SYSGUI_MAX_WINDOWS];

void sysgui_slot_draw(int slot, int x, int y, int w, int h) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return;
    sg_win_t* ww = &g_wins[slot];
    ww->client_x = x;
    ww->client_y = y;
    if (!ww->used || !ww->surf) return;

    int cw = ww->w < w ? ww->w : w;
    int ch = ww->h < h ? ww->h : h;
    if (cw <= 0 || ch <= 0) return;
    if (!gfx_clip_intersects(x, y, x + cw - 1, y + ch - 1)) return;

    if (!g_first_draw[slot]) {   // 一次性证据: 证明内核真的在合成 ring3 表面
        g_first_draw[slot] = 1;
        gfx_ser_str("[sysgui] window composited by WM (ring3 surface)\r\n");
    }

    // 合成共享表面到屏幕 (8bpp 索引, 尊重 WM 设置的裁剪框)
    const uint8_t* s = ww->surf;
    for (int yy = 0; yy < ch; yy++) {
        const uint8_t* row = s + (size_t)yy * SURF_STRIDE_PX;
        for (int xx = 0; xx < cw; xx++) {
            gfx_pixel_idx(x + xx, y + yy, row[xx]);
        }
    }
    ww->dirty = 0;
}

int sysgui_slot_key(int slot, int k) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return 0;
    sg_win_t* w = &g_wins[slot];
    if (!w->used) return 0;
    if (k == KEY_ESC) { sg_push(slot, FSOS_EV_CLOSE, 0, 0, 0); return 1; }  // 吸收, 不关窗
    sg_push(slot, FSOS_EV_KEY, (int32_t)k, 0, 0);
    return 1;
}

int sysgui_slot_mouse(int slot, int x, int y, int down) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return 0;
    sg_win_t* w = &g_wins[slot];
    if (!w->used) return 0;
    int rx = x - w->client_x;
    int ry = y - w->client_y;
    if (down) sg_push(slot, FSOS_EV_MOUSE_DOWN, rx, ry, 1);
    else      sg_push(slot, FSOS_EV_MOUSE_MOVE, rx, ry, 0);
    return 1;
}

void sysgui_on_wm_closed(int slot) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return;
    sg_win_t* w = &g_wins[slot];
    if (!w->used) return;
    // 保留槽位 (used 仍为 1) 以便客户端能取到 EV_CLOSE; WM 窗口本身已关闭。
    // 客户端随后应调用 SYS_GUI_DESTROY 或直接退出 (由 sysgui_tick_all 回收)。
    w->closed = 1;
    w->dirty = 0;
    sg_push(slot, FSOS_EV_CLOSE, 0, 0, 0);
    syslog(SYSLOG_INFO, "sysgui: window %d closed by WM (client notified)", slot);
}

// 每秒: 清理拥有者已退出的窗口
void sysgui_tick_all(void) {
    for (int i = 0; i < SYSGUI_MAX_WINDOWS; i++) {
        if (!g_wins[i].used) continue;
        if (g_wins[i].pid > 0 && sched_is_dead(g_wins[i].pid)) {
            int idx = SYSGUI_FIRST_APP + i;
            if (g_app[idx].open) wm_close_app(idx);
            syslog(SYSLOG_WARN, "sysgui: window %d owner pid %d died -> closed", i, g_wins[i].pid);
            sg_release(i);
        }
    }
}

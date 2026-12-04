// sysgui.c - 内核侧图形服务器实现 (Phase 2)
//
// 见 sysgui.h。核心数据结构: 每个 ring3 窗口拥有一块"共享表面"(8bpp 索引),
// 由内核堆分配 (恒等映射, 内核可直接读) 并映射进客户端地址空间 (PG_USER|PG_RW,
// 刻意不带 PG_OWNED —— 这样客户端进程销毁时页表回收不会误释放内核堆缓冲)。
#include "sysgui.h"
#include "cpu.h"
#include <string.h>              // memcpy: commit 时原子快照表面到合成缓冲
#include "../userland/fsos_gui.h"
#include "window.h"     // app_t / g_app / WM_TITLE_H / wm_set_focus / wm_next_z
#include "paging.h"     // paging_map_4k
#include "kheap.h"      // kmalloc
#include "sched.h"      // sched_current_pid / sched_is_dead
#include "gfx.h"        // gfx_pixel_idx / gfx_idx_rgb / gfx_clip_intersects
#include "compositor.h" // committed client frames must invalidate the desktop
#include "theme_api.h"  // theme_get_color_idx / theme_get_metric
#include "kb.h"         // KEY_ESC (转发给客户端)
#include "kutil.h"
#include "syslog.h"
#include "vga.h"         // VGA_W / WM_TASKBAR_Y 工作区
#include "shell.h"       // desktop_topbar_h
#include "ui_layout.h"   // display_ux_overhaul P2.2: ring3 默认几何
#include "boot/uefi/font8x8.h"   // g_font8x8: 内置 8x8 字体 (与 WM/终端一致)

#define EVQ_LEN         256  // WM can dispatch 128 keys before this client runs
// 表面尺寸上限 (仅作创建/缩放的合理性护栏; 实际按窗口客户区按需分配)
#define SURF_CAP_W      2560
#define SURF_CAP_H      1440

// 每个槽位在用户空间保留的映射窗口 (8MB), 足以容纳最大表面 (surf + snap 各一份)
#define SURF_VA_WINDOW  0x800000ULL

// 客户端表面的固定映射基址 (见 paging.h); 每个槽位占用 SURF_VA_WINDOW
#ifndef USER_SURFACE_BASE
#define USER_SURFACE_BASE 0x24000000ULL
#endif
#define SURF_MAP_VA(slot) (USER_SURFACE_BASE + (uint64_t)(slot) * SURF_VA_WINDOW)

typedef struct {
    int      used;
    int      pid;              // 拥有者进程
    int      w, h;             // 客户区尺寸
    int      stride;           // 行跨度 (= 宽): 像素地址 = surf[y*stride + x]
    uint8_t* surf;             // 内核侧表面指针 (恒等映射 => 可直接映射给用户)
    uint8_t* snap;             // WM 合成用的稳定快照 (客户端不可映射, 杜绝读写竞态)
    uint8_t* surf_raw;         // kmalloc 原始指针 (用于释放)
    uint8_t* snap_raw;         // kmalloc 原始指针 (用于释放)
    uint8_t* pending;          // syscall 写入的待展示快照，WM 绘制时不读取
    uint8_t* pending_raw;
    int      pending_bytes;
    int      snap_bytes, snap_w, snap_h;
    uint64_t surf_va;          // 客户端侧表面地址
    int      mapped_bytes;     // 已映射字节 (幂等)
    int      dirty;            // 需要合成
    int      dirty_x0, dirty_y0, dirty_x1, dirty_y1;
    int      closed;           // WM 已请求关闭
    int      client_x, client_y;   // 客户区屏幕原点 (draw 时记录, 用于鼠标换算)
    fsos_gui_event_t evq[EVQ_LEN];
    int      evh, evt;         // 环形队列 head/tail
    int      mouse_down;
    // Resize is state, not disposable motion. Keep the latest size outside
    // the bounded input queue and remember how many older events precede it.
    int      resize_pending, resize_before, resize_w, resize_h;
} sg_win_t;

static sg_win_t g_wins[SYSGUI_MAX_WINDOWS];

void sysgui_init(void) {
    memset(g_wins, 0, sizeof g_wins);
}

static int sg_page_bytes(int w, int h) { return (w * h + 4095) & ~4095; }

static uint8_t* sg_buffer(int bytes, uint8_t** raw_out) {
    uintptr_t raw = (uintptr_t)kmalloc((uint32_t)bytes + 4095u);
    if (!raw) return 0;
    uint8_t* p = (uint8_t*)((raw + 4095) & ~(uintptr_t)4095);
    // The final mapped page must not expose previous heap contents.
    memset(p, 0, (size_t)bytes);
    *raw_out = (uint8_t*)raw;
    return p;
}

// 为槽位分配并映射 (w*h) 字节的表面 + 同样大小的合成快照; 映射到固定槽位 VA。
// surf/snap 分开分配 (内核堆, 恒等映射), 客户页不带 PG_OWNED 故页表回收不误释放。
static int sg_alloc_surface(int slot, int w, int h) {
    sg_win_t* W = &g_wins[slot];
    int bytes = sg_page_bytes(w, h);
    uint8_t *raw = 0, *raw2 = 0;
    uint8_t* p = sg_buffer(bytes, &raw);
    if (!p) return -1;
    uint8_t* p2 = sg_buffer(bytes, &raw2);
    if (!p2) { kfree(raw); return -1; }
    uint64_t va = SURF_MAP_VA(slot);
    for (int off = 0; off < bytes; off += 0x1000) {
        // W^X: 共享表面是纯数据缓冲, 必须 PG_NX (可写不可执行), 否则 wx_check 拒绝。
        if (paging_map_4k(va + off, (uint64_t)(uintptr_t)(p + off),
                          PG_USER | PG_RW | PG_NX) != 0) {
            for (int undo = 0; undo < off; undo += 0x1000) paging_unmap_4k(va + undo);
            kfree(raw); kfree(raw2); return -1;
        }
    }
    W->surf_raw = raw; W->surf = p;
    W->pending_raw = raw2; W->pending = p2; W->pending_bytes = bytes;
    W->stride = w; W->w = w; W->h = h;
    W->mapped_bytes = bytes;
    return 0;
}

static int sg_drop_motion(sg_win_t* w) {
    int before = 0;
    for (int i = w->evh; i != w->evt; i = (i + 1) % EVQ_LEN) {
        if (w->evq[i].type != FSOS_EV_MOUSE_MOVE) { before++; continue; }
        if (w->resize_pending && before < w->resize_before) w->resize_before--;
        int last = (w->evt + EVQ_LEN - 1) % EVQ_LEN;
        for (int at = i; at != last; at = (at + 1) % EVQ_LEN)
            w->evq[at] = w->evq[(at + 1) % EVQ_LEN];
        w->evt = last;
        return 1;
    }
    return 0;
}

static void sg_push(int slot, uint32_t type, int32_t a, int32_t b, int32_t c) {
    sg_win_t* w = &g_wins[slot];
    uint64_t flags = irq_save();
    if (type == FSOS_EV_RESIZE) {
        w->resize_pending = 1;
        w->resize_w = a; w->resize_h = b;
        w->resize_before = (w->evt - w->evh + EVQ_LEN) % EVQ_LEN;
        irq_restore(flags);
        return;
    }
    // Adjacent motion updates are replaceable unless a resize separates them.
    int queued = (w->evt - w->evh + EVQ_LEN) % EVQ_LEN;
    if (queued && type == FSOS_EV_MOUSE_MOVE &&
        (!w->resize_pending || w->resize_before < queued)) {
        int last = (w->evt + EVQ_LEN - 1) % EVQ_LEN;
        if (w->evq[last].type == type) {
            w->evq[last] = (fsos_gui_event_t){type, a, b, c};
            irq_restore(flags);
            return;
        }
    }
    int next = (w->evt + 1) % EVQ_LEN;
    if (next == w->evh) {
        if (type == FSOS_EV_MOUSE_MOVE) { irq_restore(flags); return; }
        if (sg_drop_motion(w)) next = (w->evt + 1) % EVQ_LEN;
        else if (type == FSOS_EV_CLOSE || type == FSOS_EV_MOUSE_UP) {
            w->evh = (w->evh + 1) % EVQ_LEN;
            if (w->resize_pending && w->resize_before > 0) w->resize_before--;
        }
        else { irq_restore(flags); return; }
    }
    w->evq[w->evt].type = type;
    w->evq[w->evt].a = a;
    w->evq[w->evt].b = b;
    w->evq[w->evt].c = c;
    w->evt = next;
    irq_restore(flags);
}

static int sg_alive(sg_win_t* w) {
    return w->used && w->pid > 0 && !sched_is_dead(w->pid);
}

// 释放槽位 (不触碰 WM 窗口)
static void sg_release(int slot) {
    sg_win_t* w = &g_wins[slot];
    // A live client can destroy its window and continue running. Revoke its
    // mappings before returning these pages to the heap.
    if (w->pid == sched_current_pid())
        for (int off = 0; off < w->mapped_bytes; off += 4096)
            paging_unmap_4k(w->surf_va + (uint64_t)off);
    if (w->surf_raw) { kfree(w->surf_raw); w->surf_raw = 0; }
    if (w->pending_raw) { kfree(w->pending_raw); w->pending_raw = 0; }
    w->surf = 0; w->pending = 0; w->pending_bytes = 0;
    // snap may be in use by a preempted WM draw. Only the WM flush frees it.
    w->stride = 0; w->w = 0; w->h = 0;
    w->used = 0;
    w->pid = 0;
    w->dirty = 0;
    w->closed = 0;
    w->evh = w->evt = 0;
    w->mouse_down = 0;
    w->resize_pending = w->resize_before = 0;
    w->mapped_bytes = 0;   // 客户页随进程页表回收; 内核堆缓冲在此释放
}

// ============================================================
// 系统调用实现
// ============================================================
int sysgui_create(uint32_t w, uint32_t h, const char* title, uint64_t* out_va, int32_t* out_win) {
    if (w > SURF_CAP_W || h > SURF_CAP_H) return -1;
    ui_metrics_t metrics;
    ui_metrics_compute(VGA_W, WM_TASKBAR_Y, desktop_topbar_h(), &metrics);
    int slot = -1;
    for (int i = 0; i < SYSGUI_MAX_WINDOWS; i++) {
        app_t* a = &g_app[SYSGUI_FIRST_APP + i];
        if (g_wins[i].used && !sg_alive(&g_wins[i])) {
            if(a->open)wm_close_app(SYSGUI_FIRST_APP + i);
            sg_release(i);
        }
        // The previous window's closing/minimizing animation still belongs
        // to this slot until WM completes destruction. Never reuse it early.
        if (!g_wins[i].used && !g_wins[i].snap_raw && !a->open) { slot = i; break; }
    }
    if (slot < 0) return -1;

    sg_win_t* ww = &g_wins[slot];
    ww->pid = sched_current_pid();
    ww->evh = ww->evt = 0;
    ww->closed = 0;
    ww->used = 1;
    ww->surf_va = SURF_MAP_VA(slot);

    int cw, ch, nx, ny;
    wm_layout_ring3(&metrics, slot, (int)w, (int)h, WM_TITLE_H + 16, &nx, &ny, &cw, &ch);
    if (sg_alloc_surface(slot, cw, ch) != 0) { sg_release(slot); return -1; }

    // ---- 接入 WM: 把该槽位注册为一个真实窗口 (标题栏/拖动/焦点/关闭均免费获得) ----
    int idx = SYSGUI_FIRST_APP + slot;
    app_t* a = &g_app[idx];
    a->w = cw + 20;                        // 客户区两侧各留 10px
    a->h = ch + WM_TITLE_H + 16;           // 上 8px 下 8px + 标题栏
    a->x = nx;
    a->y = ny;
    a->ox = a->x; a->oy = a->y; a->ow = a->w; a->oh = a->h;
    a->rx = a->x; a->ry = a->y; a->rw = a->w; a->rh = a->h;
#ifdef DEBUG
    syslog(SYSLOG_INFO, "[layout] ring3 slot=%d req=%ux%u act=%dx%d",
           slot, w, h, cw, ch);
#endif
    a->minimized = 0; a->maximized = 0; a->snap_region = SNAP_NONE;
    a->fullscreen = 0; a->geom_state = WM_GEOM_NORMAL;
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
    if (w->closed || !w->surf) return -1;
    int bytes = sg_page_bytes(w->w, w->h);
    if (!w->pending || w->pending_bytes < bytes) {
        uint8_t* raw = 0;
        uint8_t* buffer = sg_buffer(bytes, &raw);
        if (!buffer) return -1;
        if (w->pending_raw) kfree(w->pending_raw);
        w->pending = buffer; w->pending_raw = raw; w->pending_bytes = bytes;
    }
    const uint8_t* previous = w->dirty ? w->pending : w->snap;
    int x0 = w->w, y0 = w->h, x1 = -1, y1 = -1;
    if (!previous || (!w->dirty && (w->snap_w != w->w || w->snap_h != w->h))) {
        x0 = y0 = 0; x1 = w->w - 1; y1 = w->h - 1;
    } else {
        for (int y = 0; y < w->h; y++) {
            const uint8_t* row = w->surf + (size_t)y * w->stride;
            const uint8_t* old = previous + (size_t)y * w->stride;
            if (!memcmp(row, old, (size_t)w->w)) continue;
            int left = 0, right = w->w - 1;
            while (left < w->w && row[left] == old[left]) left++;
            while (right > left && row[right] == old[right]) right--;
            if (left < x0) x0 = left;
            if (right > x1) x1 = right;
            if (y < y0) y0 = y;
            y1 = y;
        }
    }
    if (x1 < x0) return 0; // identical frame: no repaint and no allocation/copy churn
    // The pending buffer is never read by the compositor. A syscall may
    // interrupt WM drawing, but it cannot alter/free the displayed snapshot.
    memcpy(w->pending, w->surf, (size_t)w->w * w->h);
    if (!w->dirty) {
        w->dirty_x0 = x0; w->dirty_y0 = y0; w->dirty_x1 = x1; w->dirty_y1 = y1;
    } else {
        if (x0 < w->dirty_x0) w->dirty_x0 = x0;
        if (y0 < w->dirty_y0) w->dirty_y0 = y0;
        if (x1 > w->dirty_x1) w->dirty_x1 = x1;
        if (y1 > w->dirty_y1) w->dirty_y1 = y1;
    }
    w->dirty = 1;
    return 0;
}

// Called by the desktop before its dirty-frame decision, including when the
// client is unfocused. Consuming here keeps compositor mutation on the WM
// thread. A later commit remains pending even if it occurs while drawing.
void sysgui_flush_commits(void) {
    for (int slot = 0; slot < SYSGUI_MAX_WINDOWS; slot++) {
        sg_win_t* w = &g_wins[slot];
        app_t* a = &g_app[SYSGUI_FIRST_APP + slot];
        uint64_t flags = irq_save();
        if (!w->used && w->snap_raw) {
            kfree(w->snap_raw); w->snap_raw = 0; w->snap = 0;
            w->snap_bytes = w->snap_w = w->snap_h = 0;
        }
        if (!w->dirty || !sg_alive(w) || w->closed || !a->open || a->minimized) {
            irq_restore(flags); continue;
        }
        int width = a->w - 20, height = a->h - WM_TITLE_H - 16;
        if (width <= 0 || height <= 0) { irq_restore(flags); continue; }
        int x0 = w->dirty_x0, y0 = w->dirty_y0, x1 = w->dirty_x1, y1 = w->dirty_y1;
        uint8_t* old = w->snap; uint8_t* old_raw = w->snap_raw; int old_bytes = w->snap_bytes;
        w->snap = w->pending; w->snap_raw = w->pending_raw; w->snap_bytes = w->pending_bytes;
        w->snap_w = w->w; w->snap_h = w->h;
        w->pending = old; w->pending_raw = old_raw; w->pending_bytes = old_bytes;
        w->dirty = 0;
        int x = a->x + 10, y = a->y + WM_TITLE_H + 8;
        int sw = w->snap_w, sh = w->snap_h;
        if (width >= sw && height >= sh && (width != sw || height != sh)) {
            int scale = width / sw;
            if (height / sh < scale) scale = height / sh;
            x += (width - sw * scale) / 2; y += (height - sh * scale) / 2;
            x0 *= scale; y0 *= scale; x1 = (x1 + 1) * scale - 1; y1 = (y1 + 1) * scale - 1;
        } else {
            if (x1 >= width) x1 = width - 1;
            if (y1 >= height) y1 = height - 1;
        }
        irq_restore(flags);
        if (x1 >= x0 && y1 >= y0) compositor_invalidate(x + x0, y + y0, x1 - x0 + 1, y1 - y0 + 1);
    }
}

int sysgui_poll(int32_t win, void* evbuf, uint32_t max_events) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS) return -1;
    sg_win_t* w = &g_wins[win];
    if (!sg_alive(w) || w->pid != sched_current_pid()) return -1;
    fsos_gui_event_t* out = (fsos_gui_event_t*)evbuf;
    uint32_t n = 0;
    uint64_t flags = irq_save();
    while (n < max_events) {
        if (w->resize_pending && w->resize_before == 0) {
            out[n++] = (fsos_gui_event_t){FSOS_EV_RESIZE, w->resize_w, w->resize_h, 0};
            w->resize_pending = 0;
            continue;
        }
        if (w->evh == w->evt) break;
        out[n++] = w->evq[w->evh];
        w->evh = (w->evh + 1) % EVQ_LEN;
        if (w->resize_pending && w->resize_before > 0) w->resize_before--;
    }
    irq_restore(flags);
    if (w->closed && n == 0) return 0;
    return (int)n;
}

int sysgui_info(int32_t win, void* info_out) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS || !info_out) return -1;
    sg_win_t* w = &g_wins[win];
    if (!sg_alive(w) || w->closed || w->pid != sched_current_pid()) return -1;
    fsos_gui_info_t* info = (fsos_gui_info_t*)info_out;
    memset(info, 0, sizeof *info);
    int idx = SYSGUI_FIRST_APP + win;
    info->win = win;
    info->width = w->w;
    info->height = w->h;
    info->stride = w->stride;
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

// Transactional resize in the owner's active page table. Keep old pages and
// the displayed snapshot valid until every replacement mapping succeeds.
int sysgui_resize(int32_t win, int w, int h) {
    if (win < 0 || win >= SYSGUI_MAX_WINDOWS) return -1;
    sg_win_t* W = &g_wins[win];
    if (!sg_alive(W) || W->closed || W->pid != sched_current_pid()) return -1;
    if (w <= 0 || h <= 0 || w > SURF_CAP_W || h > SURF_CAP_H) return -1;
    if (w == W->w && h == W->h) return 0;
    int bytes = sg_page_bytes(w, h);
    uint8_t *raw = 0, *raw2 = 0;
    uint8_t* p = sg_buffer(bytes, &raw);
    if (!p) return -1;
    uint8_t* p2 = sg_buffer(bytes, &raw2);
    if (!p2) { kfree(raw); return -1; }
    int cw = w < W->w ? w : W->w, ch = h < W->h ? h : W->h;
    for (int y = 0; y < ch; y++)
        memcpy(p + (size_t)y * w, W->surf + (size_t)y * W->stride, (size_t)cw);
    uint64_t va = SURF_MAP_VA(win);
    for (int off = 0; off < bytes; off += 0x1000) {
        // W^X: 共享表面是纯数据缓冲, 必须 PG_NX (可写不可执行), 否则 wx_check 拒绝。
        if (paging_map_4k(va + off, (uint64_t)(uintptr_t)(p + off),
                          PG_USER | PG_RW | PG_NX) != 0) {
            // Existing PTE tables are still present, so restoring old leaves
            // requires no allocation and cannot fail due to memory pressure.
            for (int undo = 0; undo < off; undo += 4096) {
                if (undo < W->mapped_bytes)
                    paging_map_4k(va + undo, (uint64_t)(uintptr_t)(W->surf + undo),
                                  PG_USER | PG_RW | PG_NX);
                else paging_unmap_4k(va + undo);
            }
            kfree(raw); kfree(raw2); return -1;
        }
    }
    for (int off = bytes; off < W->mapped_bytes; off += 4096) paging_unmap_4k(va + off);
    if (W->surf_raw) kfree(W->surf_raw);
    if (W->pending_raw) kfree(W->pending_raw);
    W->surf_raw = raw; W->surf = p;
    W->pending_raw = raw2; W->pending = p2; W->pending_bytes = bytes;
    W->stride = w; W->w = w; W->h = h;
    W->mapped_bytes = bytes;
    W->dirty = 0;
    return 0;
}

// WM 在 ring3 窗口几何变化后调用: 向客户端推送 RESIZE 事件 (a=新客户区宽, b=新客户区高)
// P1B.3 (A08): 返回 0=已受理 / -1=窗口无效。队列满时 sg_push 内部 resize_pending
// 会保留最新尺寸 (L8 锁定), 故受理即视为成功, WM 可安全提交记忆值。
int sysgui_notify_resize(int slot, int w, int h) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return -1;
    if (!sg_alive(&g_wins[slot]) || g_wins[slot].closed || w <= 0 || h <= 0) return -1;
    if (w > SURF_CAP_W) w = SURF_CAP_W;
    if (h > SURF_CAP_H) h = SURF_CAP_H;
    sg_push(slot, FSOS_EV_RESIZE, w, h, 0);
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
    if (!sg_alive(w) || w->closed || w->pid != sched_current_pid() || !w->surf) return -1;
    const uint8_t* font = (const uint8_t*)g_font8x8;
    int64_t cx = x;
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
                int64_t px = cx + col, py = (int64_t)y + row;
                if (px < 0 || py < 0 || px >= w->w || py >= w->h) continue;
                w->surf[(uint32_t)py * (uint32_t)w->stride + (uint32_t)px] = (uint8_t)color;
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
    if (!ww->used || !ww->snap) return;

    if (w <= 0 || h <= 0 || ww->snap_w <= 0 || ww->snap_h <= 0) return;
    if (!gfx_clip_intersects(x, y, x + w - 1, y + h - 1)) return;

    if (!g_first_draw[slot]) {   // 一次性证据: 证明内核真的在合成 ring3 表面
        g_first_draw[slot] = 1;
        gfx_ser_str("[sysgui] window composited by WM (ring3 surface)\r\n");
    }

    // 合成共享表面到屏幕 (8bpp 索引, 尊重 WM 设置的裁剪框)
    // 读取 snap(稳定快照) 而非 surf, 避免与客户端并发写产生撕裂/闪烁
    // Snapshot and dimensions remain unchanged until the next WM flush,
    // even if this draw is preempted by a client commit, resize or destroy.
    const uint8_t* s = ww->snap;
    int sw = ww->snap_w, sh = ww->snap_h;
    if (w >= sw && h >= sh && (w != sw || h != sh)) {
        // 窗口大于表面 (未自适应尺寸的应用最大化时): 整数倍等比缩放并居中。
        // 整数倍缩放保证像素锐利(无插值模糊); 每源像素用 gfx_fill_idx 块展开,
        // 避免逐像素 gfx_pixel_idx 的调用开销 (大窗口重绘卡顿主因)。
        int scale = w / sw;
        if (h / sh < scale) scale = h / sh;
        if (scale < 1) scale = 1;
        int dw = sw * scale, dh = sh * scale;
        int ox = x + (w - dw) / 2, oy = y + (h - dh) / 2;
        for (int sy = 0; sy < sh; sy++) {
            const uint8_t* row = s + (size_t)sy * (size_t)sw;
            int dy0 = oy + sy * scale;
            if (!gfx_clip_intersects(ox, dy0, ox + dw - 1, dy0 + scale - 1)) continue;
            for (int sx = 0; sx < sw; sx++)
                gfx_fill_idx(ox + sx * scale, dy0,
                             ox + sx * scale + scale - 1, dy0 + scale - 1, row[sx]);
        }
        return;
    }
    // 1:1 路径 (窗口不大于表面, 如已自适应的终端): 整块批量 blit (LUT 预展开, 比逐像素快一个数量级)
    int cw = sw < w ? sw : w;
    int ch = sh < h ? sh : h;
    if (cw == sw) gfx_blit_idx(x, y, cw, ch, s);
    else for (int yy = 0; yy < ch; yy++)
        gfx_blit_idx(x, y + yy, cw, 1, s + (size_t)yy * sw);
    // Only sysgui_flush_commits consumes pending frames. Clearing here could
    // lose a newer client commit arriving during composition.
}

int sysgui_slot_key(int slot, int k) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return 0;
    sg_win_t* w = &g_wins[slot];
    if (!sg_alive(w) || w->closed) return 0;
    if (k == KEY_ESC) { sg_push(slot, FSOS_EV_CLOSE, 0, 0, 0); return 1; }  // 吸收, 不关窗
    sg_push(slot, FSOS_EV_KEY, (int32_t)k, 0, 0);
    return 1;
}

int sysgui_slot_mouse(int slot, int x, int y, int down) {
    if (slot < 0 || slot >= SYSGUI_MAX_WINDOWS) return 0;
    sg_win_t* w = &g_wins[slot];
    if (!sg_alive(w) || w->closed) return 0;
    app_t* a = &g_app[SYSGUI_FIRST_APP + slot];
    int rx = x - a->x - 10, ry = y - a->y - WM_TITLE_H - 8;
    int cw = a->w - 20, ch = a->h - WM_TITLE_H - 16;
    int sw = w->snap_w ? w->snap_w : w->w, sh = w->snap_h ? w->snap_h : w->h;
    if (sw > 0 && sh > 0 && cw >= sw && ch >= sh && (cw != sw || ch != sh)) {
        int scale = cw / sw;
        if (ch / sh < scale) scale = ch / sh;
        rx -= (cw - sw * scale) / 2; ry -= (ch - sh * scale) / 2;
        if (rx >= 0) rx /= scale;
        if (ry >= 0) ry /= scale;
    }
    if (down && !w->mouse_down) sg_push(slot, FSOS_EV_MOUSE_DOWN, rx, ry, 1);
    else if (!down && w->mouse_down) sg_push(slot, FSOS_EV_MOUSE_UP, rx, ry, 0);
    else sg_push(slot, FSOS_EV_MOUSE_MOVE, rx, ry, down ? 1 : 0);
    w->mouse_down = down != 0;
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

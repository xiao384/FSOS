// gui_demo.c - FSOS ring3 GUI 客户端示例 (Phase 2)
//
// 这是一个**独立用户态进程**: 它通过 SYS_GUI_CREATE 创建窗口, 拿到一块内核映射进来
// 的共享表面, 直接在其中绘图并 commit; 键盘/鼠标事件由内核窗口服务器转发。
// 窗口的标题栏/拖动/焦点/关闭按钮由内核 WM 提供 (客户端只负责客户区像素)。
#include "gui.h"
#include "libc.h"

static gui_ctx_t g;

// 极简整数转字符串
static void u2s(char* out, unsigned v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    int p = 0;
    while (n > 0) out[p++] = t[--n];
    out[p] = 0;
}

int main(void) {
    if (gui_open(&g, 240, 140, "ring3 GUI") != 0) {
        puts("gui_demo: create window FAILED (no free slot?)");
        return 1;
    }
    printf("gui_demo: window %d opened  surface=0x%x  %dx%d stride=%d\n",
           g.win, (unsigned)(uintptr_t)g.surf, g.w, g.h, g.stride);

    uint8_t bg    = (uint8_t)gui_rgb(&g, 22, 26, 40);
    uint8_t panel = (uint8_t)gui_rgb(&g, 40, 50, 78);
    uint8_t acc   = (uint8_t)gui_rgb(&g, 90, 170, 255);
    uint8_t txt   = (uint8_t)gui_rgb(&g, 235, 240, 255);
    uint8_t warn  = (uint8_t)gui_rgb(&g, 255, 200, 80);

    // ---- 输入路由自测: 向自己的窗口注入合成按键, 验证事件能经服务器回送到客户端 ----
    int input_ok = 0;
    fsos_gui_inject(g.win, FSOS_EV_KEY, (int32_t)'k', 0, 0);
    { fsos_gui_event_t tev[4]; int tn = gui_poll(&g, tev, 4);
      for (int i = 0; i < tn; i++) if (tev[i].type == FSOS_EV_KEY && tev[i].a == 'k') { input_ok = 1; break; } }
    if (input_ok) puts("gui_demo: INPUT ROUTING OK (injected key delivered to client)");
    else          puts("gui_demo: INPUT ROUTING FAIL");

    int keys = 0, clicks = 0, quit = 0, bar = 0, frames = 0;
    char num[16];

    while (!quit) {
        fsos_gui_event_t ev[8];
        int n = gui_poll(&g, ev, 8);
        for (int i = 0; i < n; i++) {
            if (ev[i].type == FSOS_EV_CLOSE) { quit = 1; break; }
            if (ev[i].type == FSOS_EV_KEY) keys++;
            if (ev[i].type == FSOS_EV_MOUSE_DOWN) clicks++;
        }

        gui_clear(&g, bg);
        gui_frame(&g, 0, 0, g.w, g.h, acc);
        gui_fill(&g, 1, 1, g.w - 2, 20, panel);
        gui_text(&g, 6, 7, "FSOS ring3 GUI client", txt);

        gui_text(&g, 8, 30, "window id:", txt);
        u2s(num, (unsigned)g.win); gui_text(&g, 96, 30, num, warn);
        gui_text(&g, 8, 44, "keys:", txt);
        u2s(num, (unsigned)keys); gui_text(&g, 96, 44, num, warn);
        gui_text(&g, 8, 58, "clicks:", txt);
        u2s(num, (unsigned)clicks); gui_text(&g, 96, 58, num, warn);
        gui_text(&g, 8, 72, "input route:", txt);
        gui_text(&g, 96, 72, input_ok ? "OK" : "?", warn);

        gui_text(&g, 8, 82, "drawing into a kernel-shared", txt);
        gui_text(&g, 8, 94, "surface from ring3 (isolated).", txt);

        // 动画条: 证明客户端在持续推进自己的表面并 commit
        gui_fill(&g, 8 + bar, 114, 36, 10, warn);
        bar = (bar + 4) % (g.w - 60);

        gui_commit(&g);
        gui_delay_ms(40);
        if ((++frames % 50) == 0) {           // 每 ~2s 打印一次, 证明 nanosleep 循环在推进
            printf("gui_demo: alive frames=%d (nanosleep loop running)\n", frames);
        }
    }

    gui_close(&g);
    puts("gui_demo: window closed, exiting cleanly");
    return 0;
}

// overlay.c - 桌面浮层互斥仲裁 (window_startup_fix T4)
#include "overlay.h"

// wm.c 的浮层状态与控制器 (extern 引用, 便于独立单元测试)
extern int  g_start_open;
extern int  g_ctx_open;
extern int  g_force_redraw;
extern void startmenu_set_open(int open);
extern int  toolbox_is_open(void);
extern void toolbox_close(void);

int overlay_visible_count(void){
    int n = 0;
    if (g_start_open) n++;
    if (g_ctx_open) n++;
    if (toolbox_is_open()) n++;
    return n;
}

void overlay_close_except(overlay_kind_t keep){
    if (keep != OVERLAY_START && g_start_open) { g_start_open = 0; startmenu_set_open(0); }
    if (keep != OVERLAY_CTX) g_ctx_open = 0;
    if (keep != OVERLAY_TOOLBOX && toolbox_is_open()) toolbox_close();
    g_force_redraw = 1;
}
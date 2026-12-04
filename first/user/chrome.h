// chrome.h - 内置 Google Chrome 启动编排与降级决策接口
//
// chrome.c 在启动前逐位检查 linux_caps 能力位, 任一不满足即拒绝启动并降级
// 到原生浏览器 browser.c, 绝不伪造运行成功 (spec 5.4.1-10, 6.4-3)。
// 能力位随 P1-P5 阶段推进逐步置位; P0 现状下始终降级。
#ifndef CHROME_H
#define CHROME_H

typedef enum {
    CHROME_IDLE = 0, CHROME_STARTING, CHROME_RUNNING, CHROME_FAILED, CHROME_DEGRADED
} chrome_state_t;

typedef enum {
    CHROME_DEGRADE_NONE = 0, CHROME_DEGRADE_DEPS, CHROME_DEGRADE_THREADS,
    CHROME_DEGRADE_SOCKETS, CHROME_DEGRADE_GFX, CHROME_DEGRADE_MEM,
    CHROME_DEGRADE_CRASH
} chrome_degrade_reason_t;

// app_t 生命周期接口 (与 editor/filemgr/browser 签名一致)
void           chrome_open(void);
void           chrome_close(void);
void           chrome_draw(int x, int y, int w, int h);
int            chrome_key(int k);
int            chrome_on_mouse(int mx, int my, int ldown);
int            chrome_on_wheel(int delta);   // T4.3: 滚轮 -> X11 button 4/5
int            chrome_tick(void);

// 只读状态查询
chrome_state_t           chrome_get_state(void);
chrome_degrade_reason_t  chrome_get_degrade_reason(void);

#endif // CHROME_H
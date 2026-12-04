// browser.h - FSOS 原生浏览器 (Chrome 风格) 应用接口
//
// 这是一个运行在 FSOS 内核上的原生 GUI 应用, 复用系统的 GUI 框架
// (gfx/cjk/theme/control) 与网络栈 (DNS + TCP + wget). 它真实发起
// HTTP 请求并渲染返回的 HTML 文本/标题/列表/链接, 是一个可作为系统
// 组件长期维护的浏览器, 而非演示样例.
#ifndef BROWSER_H
#define BROWSER_H

// 由 window.c / wm 调用, 与 editor/filemgr 等应用一致的 app_t 生命周期
void browser_open(void);
void browser_close(void);
void browser_draw(int x, int y, int w, int h);
int  browser_key(int k);
int  browser_on_mouse(int mx, int my, int ldown);
int  browser_tick(void);

// 地址协议判定与 HTTPS 不支持提示 (降级路径, spec 5.5.3-3)
int  browser_url_is_https(const char* url);
void browser_show_unsupported(const char* url);

#endif // BROWSER_H

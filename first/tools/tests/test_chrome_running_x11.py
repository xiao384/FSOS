import unittest
from test_gui_framework import run_c


COMMON_STUBS = r'''
#include <stdarg.h>
static int g_browser_opened = 0;
void browser_open(void){ g_browser_opened++; }
void browser_draw(int x,int y,int w,int h){(void)x;(void)y;(void)w;(void)h;}
int  browser_key(int k){(void)k;return 0;}
int  browser_on_mouse(int x,int y,int d){(void)x;(void)y;(void)d;return 0;}
int  browser_tick(void){return 0;}
void browser_close(void){ g_browser_opened--; }
static uint32_t g_ticks = 0;
uint32_t get_ticks(void){return g_ticks;}
void sleep_ms(uint32_t n){(void)n;}
static int g_linux_exec_ret = -1;
int linux_exec(const char* p){(void)p;return g_linux_exec_ret;}
int linux_execve_argv(const char* p, const char* const* a, int ac,
                      const char* const* e, int ec){
    (void)p;(void)a;(void)ac;(void)e;(void)ec;return g_linux_exec_ret;
}
static int g_first_window = 0;
int x11_channel_pump(int ci){(void)ci;return 0;}
int x11_channel_first_window_seen(int ci){(void)ci;return g_first_window;}
int x11_channel_accept(int fd){(void)fd;return -9;}
int x11_channel_has_client(void){return 0;}
void x11_channel_close(int ci){(void)ci;}
void syslog(int l,const char* f,...){(void)l;(void)f;}
void syslog_init(void){}
int  syslog_count(void){return 0;}
int  syslog_read(int i,int* lv,char* b,int n){(void)i;(void)lv;(void)b;(void)n;return 0;}
void syslog_flush(void){}
void kpanic(const char* m){(void)m;}
static linux_caps_t g_caps;
void linux_caps_probe(linux_caps_t* o){ if(o) *o = g_caps; }
void cjk_text(int x,int y,const char* s,uint8_t fg,uint8_t bg){(void)x;(void)y;(void)s;(void)fg;(void)bg;}
static int g_flip_count = 0;
void gfx_flip(void){ g_flip_count++; }
'''


class TestChromeRunningX11(unittest.TestCase):
    def test_running_key_injects_x11(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    x11_server_reset();
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=256;
    g_linux_exec_ret = 100;
    chrome_open();
    g_session.state = CHROME_RUNNING;
    chrome_key(65);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 2);
    assert(evt[1] == 65);
    fprintf(stderr, "chrome_running: key inject OK\n");
    return 0;
}
''', ['kernel/core/x11_server.c', 'kernel/core/x11_resource.c', 'kernel/core/linux_caps.c'], stub_gfx=True)

    def test_running_mouse_injects_x11(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    x11_server_reset();
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=256;
    g_linux_exec_ret = 100;
    chrome_open();
    g_session.state = CHROME_RUNNING;
    chrome_on_mouse(100, 200, 1);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, sizeof(evt));
    assert(n >= 32);
    assert(evt[0] == 4);
    int x = evt[16] | (evt[17] << 8);
    int y = evt[18] | (evt[19] << 8);
    assert(x == 100 && y == 200);
    fprintf(stderr, "chrome_running: mouse inject OK\n");
    return 0;
}
''', ['kernel/core/x11_server.c', 'kernel/core/x11_resource.c', 'kernel/core/linux_caps.c'], stub_gfx=True)

    def test_running_wheel_injects_x11_scroll(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    x11_server_reset();
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=256;
    g_linux_exec_ret = 100;
    chrome_open();
    g_session.state = CHROME_RUNNING;
    // T4.3: 上滚 -> button 4
    assert(chrome_on_wheel(1) == 1);
    uint8_t evt[64];
    int n = x11_server_poll_event(evt, 32);
    assert(n == 32);
    assert(evt[0] == 4 && evt[1] == 4);       // ButtonPress button 4
    // 下滚 -> button 5
    x11_server_reset();
    assert(chrome_on_wheel(-1) == 1);
    n = x11_server_poll_event(evt, 32);
    assert(n == 32);
    assert(evt[0] == 4 && evt[1] == 5);       // ButtonPress button 5
    fprintf(stderr, "chrome_running: wheel inject OK\n");
    return 0;
}
''', ['kernel/core/x11_server.c', 'kernel/core/x11_resource.c', 'kernel/core/linux_caps.c'], stub_gfx=True)

    def test_running_dirty_triggers_flip(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    x11_server_reset();
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=256;
    g_linux_exec_ret = 100;
    chrome_open();
    g_session.state = CHROME_RUNNING;
    g_flip_count = 0;
    x11_server_mark_dirty(10, 10, 100, 100);
    chrome_draw(0, 0, 800, 600);
    assert(g_flip_count == 1);
    int x0,y0,x1,y1;
    assert(!x11_server_get_dirty_rect(&x0,&y0,&x1,&y1));
    fprintf(stderr, "chrome_running: dirty flip OK\n");
    return 0;
}
''', ['kernel/core/x11_server.c', 'kernel/core/x11_resource.c', 'kernel/core/linux_caps.c'], stub_gfx=True)

    def test_running_tick_active(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=256;
    g_linux_exec_ret = 100;
    chrome_open();
    g_session.state = CHROME_RUNNING;
    assert(chrome_tick() == 1);
    assert(chrome_get_state() == CHROME_RUNNING);
    fprintf(stderr, "chrome_running: tick active OK\n");
    return 0;
}
''', ['kernel/core/x11_server.c', 'kernel/core/x11_resource.c', 'kernel/core/linux_caps.c'], stub_gfx=True)

    def test_degraded_still_browser(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=0; g_caps.threads=0; g_caps.futex=0;
    g_caps.sockets=0; g_caps.gfx=0; g_caps.mem_ok=0; g_caps.mem_budget=0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(g_browser_opened == 1);
    chrome_key(65);
    chrome_on_mouse(10, 20, 1);
    assert(chrome_tick() == 0);
    fprintf(stderr, "chrome_running: degraded still browser OK\n");
    return 0;
}
''', ['kernel/core/x11_server.c', 'kernel/core/x11_resource.c', 'kernel/core/linux_caps.c'], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
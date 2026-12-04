import unittest
from test_gui_framework import run_c


COMMON_STUBS = r'''
static int g_browser_opened = 0;
static int g_browser_closed = 0;
void browser_open(void){ g_browser_opened++; }
void browser_draw(int x,int y,int w,int h){(void)x;(void)y;(void)w;(void)h;}
int  browser_key(int k){(void)k;return 0;}
int  browser_on_mouse(int x,int y,int d){(void)x;(void)y;(void)d;return 0;}
int  browser_tick(void){return 0;}
void browser_close(void){ g_browser_closed++; }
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
static int g_blob_exists = 0;
int linux_blob_exists(const char* path){(void)path;return g_blob_exists;}  /* T6.4 */
static linux_caps_t g_caps;
void linux_caps_probe(linux_caps_t* o){ if(o) *o = g_caps; }
'''


class TestChromeRuntime(unittest.TestCase):
    def test_p0_all_missing_degrades_to_browser(self):
        run_c(r'''
#include <assert.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=0; g_caps.threads=0; g_caps.futex=0;
    g_caps.sockets=0; g_caps.gfx=0; g_caps.mem_ok=0; g_caps.mem_budget=0;
    g_browser_opened = 0;
    chrome_open();
    fprintf(stderr,"P0: state=%d reason=%d browser_opened=%d\n",
            (int)chrome_get_state(),(int)chrome_get_degrade_reason(),g_browser_opened);
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_DEPS);
    assert(g_browser_opened == 1);
    assert(chrome_get_state() != CHROME_RUNNING);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_partial_missing_degrades_correct_reason(self):
        run_c(r'''
#include <assert.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=0; g_caps.futex=0;
    g_caps.sockets=0; g_caps.gfx=0; g_caps.mem_ok=0; g_caps.mem_budget=0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_THREADS);
    assert(g_browser_opened == 1);

    g_caps.threads=1; g_caps.futex=0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_THREADS);

    g_caps.futex=1; g_caps.sockets=0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_SOCKETS);

    g_caps.sockets=1; g_caps.gfx=0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_GFX);

    g_caps.gfx=1; g_caps.mem_ok=0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_MEM);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_all_satisfied_but_exec_fails_degrades_crash(self):
        run_c(r'''
#include <assert.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=0;
    g_linux_exec_ret = -1;
    g_browser_opened = 0;
    chrome_open();
    fprintf(stderr,"EXEC_FAIL: state=%d reason=%d\n",
            (int)chrome_get_state(),(int)chrome_get_degrade_reason());
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_CRASH);
    assert(g_browser_opened == 1);
    assert(chrome_get_state() != CHROME_RUNNING);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_starting_timeout_degrades_crash(self):
        run_c(r'''
#include <assert.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=0;
    g_linux_exec_ret = 100;
    g_ticks = 0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_state() == CHROME_STARTING);
    assert(chrome_get_state() != CHROME_RUNNING);

    g_ticks = 3000;
    int r = chrome_tick();
    assert(r == 1);
    assert(chrome_get_state() == CHROME_STARTING);

    g_ticks = 5001;
    g_browser_opened = 0;
    r = chrome_tick();
    fprintf(stderr,"TIMEOUT: state=%d reason=%d browser_opened=%d\n",
            (int)chrome_get_state(),(int)chrome_get_degrade_reason(),g_browser_opened);
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_CRASH);
    assert(g_browser_opened == 1);
    assert(chrome_get_state() != CHROME_RUNNING);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_close_resets_session(self):
        run_c(r'''
#include <assert.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=0; g_caps.threads=0; g_caps.futex=0;
    g_caps.sockets=0; g_caps.gfx=0; g_caps.mem_ok=0; g_caps.mem_budget=0;
    chrome_open();
    assert(chrome_get_state() == CHROME_DEGRADED);
    chrome_close();
    assert(chrome_get_state() == CHROME_IDLE);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_NONE);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_chrome_env_check_and_config_persistence(self):
        run_c(r'''
#include <assert.h>
#include <stdio.h>
#include "chrome_env.c"
''' + COMMON_STUBS + r'''
int main(void){
    chrome_env_result_t r;

    g_caps.interp=0; g_caps.threads=0; g_caps.futex=0;
    g_caps.sockets=0; g_caps.gfx=0; g_caps.mem_ok=0; g_caps.mem_budget=0;
    chrome_env_check(&r);
    fprintf(stderr,"ENV_P0: match=%d caps=%d arch=%d reason=[%s]\n",r.match,r.caps_match,r.arch_match,r.reason);
    assert(r.match == 0);
    assert(r.caps_match == 0);

    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=0;
    g_blob_exists = 1;   /* T6.4: 模拟资产存在 */
    chrome_env_check(&r);
    fprintf(stderr,"ENV_OK: match=%d caps=%d arch=%d reason=[%s]\n",r.match,r.caps_match,r.arch_match,r.reason);
    assert(r.match == 1);
    assert(r.caps_match == 1);
    assert(r.arch_match == 1);

    chrome_env_check(0);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_oom_degrades_mem(self):
        run_c(r'''
#include <assert.h>
#include <stdio.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=0;
    g_linux_exec_ret = -12;
    g_browser_opened = 0;
    chrome_open();
    fprintf(stderr,"OOM: state=%d reason=%d\n",
            (int)chrome_get_state(),(int)chrome_get_degrade_reason());
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_degrade_reason() == CHROME_DEGRADE_MEM);
    assert(g_browser_opened == 1);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_caps_p5_all_satisfied(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "linux_caps.c"
static linux_caps_t g_probe_out;
void linux_caps_probe(linux_caps_t* out){
    if (!out) return;
    *out = g_probe_out;
}
int main(void){
    g_probe_out.interp=1; g_probe_out.threads=1; g_probe_out.futex=1;
    g_probe_out.sockets=1; g_probe_out.gfx=1; g_probe_out.mem_ok=1;
    g_probe_out.mem_budget=0;

    linux_caps_t c;
    linux_caps_get(&c);
    assert(c.interp==1 && c.threads==1 && c.futex==1);
    assert(c.sockets==1 && c.gfx==1 && c.mem_ok==1);
    assert(linux_caps_first_missing(&c) == LINUX_CAP_OK);

    fprintf(stderr,"P5: all caps satisfied -> first_missing=%d (OK=%d)\n",
            (int)linux_caps_first_missing(&c),(int)LINUX_CAP_OK);
    return 0;
}
''', [], stub_gfx=True)

    def test_t2_7_no_first_window_degrades_after_timeout(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=0;
    g_linux_exec_ret = 100;           // linux_execve_argv 成功
    g_first_window = 0;               // 无首窗
    g_ticks = 0;
    g_browser_opened = 0;
    chrome_open();
    assert(chrome_get_state() == CHROME_STARTING);
    g_ticks = 6000;                   // 超 5s 首窗超时
    chrome_tick();
    assert(chrome_get_state() == CHROME_DEGRADED);
    assert(chrome_get_state() != CHROME_RUNNING);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)

    def test_t2_7_first_window_transitions_to_running(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "chrome.c"
''' + COMMON_STUBS + r'''
int main(void){
    g_caps.interp=1; g_caps.threads=1; g_caps.futex=1;
    g_caps.sockets=1; g_caps.gfx=1; g_caps.mem_ok=1; g_caps.mem_budget=0;
    g_linux_exec_ret = 100;
    g_first_window = 0;
    g_ticks = 0;
    chrome_open();
    assert(chrome_get_state() == CHROME_STARTING);
    g_first_window = 1;               // 模拟首窗出现
    chrome_tick();
    assert(chrome_get_state() == CHROME_RUNNING);
    assert(chrome_get_state() != CHROME_DEGRADED);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c', 'kernel/core/linux_caps.c', 'kernel/core/x11_server.c', 'kernel/core/x11_resource.c'], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
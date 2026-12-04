"""T6: Dock 放大状态可观测日志单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include "taskbar.c"
#include "animation.c"

static sysconf_t dock_test_conf;
/* Explicit 5-pin layout matches these fixtures' hard-coded icon coordinates. */
sysconf_t* sysconf(void){
    static const uint8_t apps[5]={6,5,8,3,10};
    if(dock_test_conf.dock_version!=0xD1){
        dock_test_conf.dock_version=0xD1;dock_test_conf.dock_count=5;
        for(int i=0;i<5;i++)dock_test_conf.dock_apps[i]=apps[i];
    }
    return &dock_test_conf;
}
int sysconf_save_dock(const uint8_t* apps,int count){(void)apps;(void)count;return 0;}
int theme_get_font_h(font_token_t id){(void)id;return 16;}
int cjk_ui_text_w(const char* s){int n=0;while(*s++)n++;return n*8;}
int cjk_ui_text_ellipsis(int x,int y,const char*s,int w,uint8_t fg,uint8_t bg){(void)x;(void)y;(void)s;(void)w;(void)fg;(void)bg;return 0;}


app_t g_app[NAPP];
int g_start_open = 0;
int wm_get_focus(void) { return -1; }
void draw_icon_big(int kind, int x, int y, int size) { (void)kind;(void)x;(void)y;(void)size; }

int theme_get_metric(metric_token_t id) {
    switch(id) {
        case METRIC_DOCK_HEIGHT: return 64;
        case METRIC_DOCK_MARGIN_BOTTOM: return 4;
        case METRIC_DOCK_ICON_SPACING: return 8;
        case METRIC_DOCK_ICON_SIZE: return 48;
        case METRIC_DOCK_MAGNIFY_FACTOR: return 150;
        default: return 10;
    }
}
uint8_t theme_get_color_idx(color_token_t id) { (void)id; return 0; }
int theme_get_radius(radius_token_t id) { (void)id; return 4; }
int theme_get_surface_alpha(void) { return 128; }

static uint32_t g_test_ticks = 0;
uint32_t get_ticks(void) { return g_test_ticks; }

int gfx_width(void) { return 640; }
int gfx_height(void) { return 480; }

static int g_log_debug = 0;
static int g_log_warn = 0;
void syslog(int level, const char* fmt, ...) {
    (void)fmt;
    if (level == SYSLOG_DEBUG) g_log_debug++;
    else if (level == SYSLOG_WARN) g_log_warn++;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockMagnifyLog(unittest.TestCase):

    def test_hit_change_triggers_debug(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(g_log_debug==0);
    dock_resolve_hit(260,440);
    assert(g_log_debug>0);
    return 0;
}
''', [])

    def test_phase_transition_triggers_debug(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(g_log_debug==0);
    dock_state_on_hit_change(3);
    assert(g_log_debug>0);
    return 0;
}
''', [])

    def test_stationary_hysteresis_does_not_flood_logs(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    assert(g_log_warn==0);
    for(int i=0;i<1000;i++)assert(dock_resolve_hit(234,440)==2);
    assert(g_log_warn==0&&g_log_debug==0);
    return 0;
}
''', [])

    def test_size_clamp_triggers_warn(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    int base=48, factor=300;
    assert(g_log_warn==0);
    dock_size_for(3,3,-1,PHASE_HELD,1000,base,factor);
    assert(g_log_warn>0);
    return 0;
}
''', [])

    def test_base_idle_no_logs(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(g_log_debug==0 && g_log_warn==0);
    dock_size_for(3,-1,-1,PHASE_BASE,1000,48,150);
    assert(g_log_debug==0 && g_log_warn==0);
    return 0;
}
''', [])

    def test_no_log_when_hit_unchanged(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    g_dock_state.hovered_idx=2;
    g_dock_state.phase=PHASE_HELD;
    int before=g_log_debug;
    dock_resolve_hit(260,440);
    assert(g_log_debug==before);
    return 0;
}
''', [])

    def test_multiple_phase_transitions_log_each(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    int after_rising=g_log_debug;
    assert(after_rising>=1);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    dock_state_on_hit_change(5);
    assert(g_log_debug>after_rising);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()

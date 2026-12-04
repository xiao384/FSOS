"""T5: Dock 会话重置清空放大态单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include "taskbar.c"
#include "animation.c"

static sysconf_t dock_test_conf;
sysconf_t* sysconf(void){return &dock_test_conf;}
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

void syslog(int level, const char* fmt, ...) { (void)level;(void)fmt; }
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDockSessionReset(unittest.TestCase):

    def test_reset_from_rising(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    assert(g_dock_state.phase==PHASE_RISING);
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    assert(g_dock_state.prev_hovered_idx==-1);
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    return 0;
}
''', [])

    def test_reset_from_held(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(g_dock_state.phase==PHASE_HELD);
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    assert(g_dock_state.prev_hovered_idx==-1);
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    return 0;
}
''', [])

    def test_reset_from_transition(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    dock_state_on_hit_change(5);
    assert(g_dock_state.phase==PHASE_TRANSITION);
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    assert(g_dock_state.prev_hovered_idx==-1);
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    return 0;
}
''', [])

    def test_reset_from_falling(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    dock_state_on_hit_change(-1);
    assert(g_dock_state.phase==PHASE_FALLING);
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    assert(g_dock_state.prev_hovered_idx==-1);
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    return 0;
}
''', [])

    def test_cancel_called_when_anim_active(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    anim_id_t anim=g_dock_state.magnify_anim;
    assert(anim!=ANIM_INVALID);
    assert(anim_is_active(anim));
    taskbar_session_reset();
    assert(!anim_is_active(anim));
    return 0;
}
''', [])

    def test_cancel_not_called_when_invalid(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    taskbar_session_reset();
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    return 0;
}
''', [])

    def test_idempotent(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    taskbar_session_reset();
    taskbar_session_reset();
    taskbar_session_reset();
    assert(g_dock_state.phase==PHASE_BASE);
    assert(g_dock_state.hovered_idx==-1);
    assert(g_dock_state.prev_hovered_idx==-1);
    assert(g_dock_state.magnify_anim==ANIM_INVALID);
    return 0;
}
''', [])

    def test_magnify_active_zero_after_reset(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    assert(taskbar_get_magnify_active()==1);
    taskbar_session_reset();
    assert(taskbar_get_magnify_active()==0);
    return 0;
}
''', [])

    def test_reset_via_init_equivalent(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init(); taskbar_init();
    dock_state_on_hit_change(3);
    g_test_ticks+=200; anim_tick(); dock_state_tick();
    taskbar_session_reset();
    int x1,y1,w1,h1; taskbar_get_magnify_rect(&x1,&y1,&w1,&h1);
    taskbar_init();
    int x2,y2,w2,h2; taskbar_get_magnify_rect(&x2,&y2,&w2,&h2);
    assert(x1==x2 && y1==y2 && w1==w2 && h1==h2);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()
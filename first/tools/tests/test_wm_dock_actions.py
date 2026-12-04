"""Exercise production Dock/WM lifecycle handlers against real window animation."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


def extract(source, name):
    match = re.search(r"^static\s+\w+\s+" + name + r"\s*\([^;]*?\)\s*\{", source, re.M)
    if not match:
        raise AssertionError(f"Missing WM handler: {name}")
    opening = source.index("{", match.start())
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include "window.h"
#include "taskbar.h"
#include "event_queue.h"
#include "overlay.h"
#include "toolbox.h"
#include "startmenu.h"
#include "sysgui.h"
#include "sysconf.h"
#include "syslog.h"
#include "kb.h"
app_t g_app[NAPP];
int g_start_open,g_force_redraw;
static int g_closing[NAPP],g_client_mouse_capture=-1,g_resize_edges;
static int g_ev_quit,g_show_help,g_wm_skip,toolbox,menu,hit_action=-1,spawned,opened;
static int panel_clicks,menu_clicks;
static uint32_t now;
static const char* language;
#define TASKBAR_Y 440
#define g_focus (wm_get_focus())
#define g_drag (wm_get_drag())
#define win_hit wm_hit_test
uint32_t get_ticks(void){return now;}
int gfx_width(void){return 640;}
int gfx_height(void){return 480;}
int desktop_topbar_h(void){return 24;}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){(void)a;(void)x;(void)y;(void)w;(void)h;}
void safe_callback_on_mouse(app_t*a,int x,int y,int down){(void)a;(void)x;(void)y;(void)down;}
void syslog(int level,const char* fmt,...){(void)level;(void)fmt;}
void taskbar_context_close(void){menu=0;}
void taskbar_feedback(int action){(void)action;}
int taskbar_scroll(int direction){(void)direction;return 1;}
int taskbar_item_center(int action,int* x,int* y){(void)action;*x=300;*y=460;return 1;}
void taskbar_get_rect(int*x,int*y,int*w,int*h){*x=100;*y=440;*w=440;*h=40;}
int taskbar_hit_action(int x,int y){return x==300&&y>=420&&y<480?hit_action:-1;}
void overlay_close_except(overlay_kind_t keep){if(keep!=OVERLAY_START)g_start_open=0;if(keep!=OVERLAY_TOOLBOX)toolbox=0;}
void startmenu_set_open(int open){g_start_open=open;}
void toolbox_open(void){toolbox=1;}
void toolbox_close(void){toolbox=0;}
int toolbox_is_open(void){return toolbox;}
int toolbox_on_click(int x,int y){(void)x;(void)y;panel_clicks++;return TOOLBOX_NONE;}
int toolbox_on_key(int key,int mods){(void)key;(void)mods;return TOOLBOX_NONE;}
int startmenu_on_click(int x,int y){(void)x;(void)y;menu_clicks++;return STARTMENU_NONE;}
int startmenu_on_key(int key,int mods){(void)key;(void)mods;return STARTMENU_NONE;}
void desktop_topbar_menu_close(void){}
void sidebar_set_open(int open){(void)open;}
int kb_mods(void){return 0;}
void desktop_poweroff(void){}
void kernel_spawn_userland(const char* name){assert(!strcmp(name,"terminal"));spawned++;}
void sysconf_set_dev_app(int app){assert(app==DEV_APP_DEVSTUDIO);}
void devstudio_open_language(const char* name){language=name;}
void settings_open(void){opened++;}
static void dev_open(void){opened++;}
void editor_open(void){opened++;}
void filemgr_open(void){opened++;}
void taskmgr_open(void){opened++;}
void disktool_open(void){opened++;}
void chrome_open(void){opened++;}
void vscode_open(void){opened++;}
void vscode_close(void){}
void seccenter_open(void){opened++;}
void syslogview_open(void){opened++;}
static void destroy_app(int idx){
    g_closing[idx]=0;wm_window_anim_cancel(&g_app[idx]);g_app[idx].open=0;
    g_app[idx].minimized=0;wm_focus_top();
}
static int launch(int act);
static void init(void){
    theme_init(1,2);anim_init();wm_set_focus(-1);wm_set_maxz(1);
    for(int i=0;i<NAPP;i++){
        g_app[i]=(app_t){0};g_app[i].name="Test";g_app[i].x=40;g_app[i].y=40;
        g_app[i].w=300;g_app[i].h=200;wm_window_anim_cancel(&g_app[i]);
    }
}
static void advance(void){
    now+=1000;anim_tick();wm_window_anim_tick();
    for(int i=0;i<NAPP;i++)if(g_closing[i]&&!wm_window_anim_active(&g_app[i]))destroy_app(i);
}
static void click_dock(int action){
    hit_action=action;gui_event_t ev={0};ev.type=EV_MOUSE_LEFT;ev.x=300;ev.y=450;
    assert(h_taskbar(&ev));
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class WmDockActionsTests(unittest.TestCase):
    def check(self, body):
        source = (ROOT / "user/wm.c").read_text(encoding="utf-8")
        names = ("close_app", "wm_minimize_app", "launch", "hk_terminal", "dock_command",
                 "h_taskbar", "cycle_focus", "hk_show_desktop", "h_toolbox", "h_start_menu", "h_window")
        handlers = "\n".join(extract(source, name) for name in names)
        adapter = ADAPTER.replace("static int launch(int act);", "static int launch(int act);\nstatic int h_taskbar(const gui_event_t* ev);")
        run_c(adapter + handlers + "\nint main(void){init();" + body + "return 0;}\n",
              ["user/window.c", "user/animation.c", "user/theme.c", "user/cjk.c"])

    def test_dock_minimize_cancels_open_animation_and_restore_survives_final_tick(self):
        self.check(r'''
click_dock(6);assert(g_app[6].open&&g_focus==6&&wm_window_anim_active(&g_app[6]));
click_dock(6);assert(g_app[6].minimized&&!wm_window_anim_active(&g_app[6])&&g_focus==-1);
advance();assert(g_app[6].minimized);
click_dock(6);assert(!g_app[6].minimized&&g_focus==6);
advance();assert(g_app[6].open&&!g_app[6].minimized);
assert(opened==1);
''')

    def test_clicking_closing_window_restores_instead_of_minimizing_or_destroying(self):
        self.check(r'''
click_dock(6);advance();close_app(6);assert(g_closing[6]);
click_dock(6);assert(!g_closing[6]&&g_app[6].open&&!g_app[6].minimized&&g_focus==6);
advance();assert(g_app[6].open&&!g_app[6].minimized);
click_dock(6);assert(g_app[6].minimized);
''')

    def test_background_window_is_focused_and_context_minimize_reuses_same_transition(self):
        self.check(r'''
click_dock(6);click_dock(5);assert(g_focus==5);int before=g_app[5].z;
click_dock(6);assert(g_focus==6&&!g_app[6].minimized&&g_app[6].z>before);
dock_command(DOCK_CMD_MINIMIZE,6);assert(g_app[6].minimized&&!wm_window_anim_active(&g_app[6])&&g_focus==5);
dock_command(DOCK_CMD_LAUNCH,6);assert(g_focus==6&&!g_app[6].minimized);
advance();assert(g_app[6].open&&!g_app[6].minimized);
''')

    def test_show_desktop_cancels_all_opening_animations(self):
        self.check(r'''
click_dock(6);click_dock(5);g_start_open=1;toolbox=1;
hk_show_desktop();assert(g_focus==-1&&!g_start_open&&!toolbox);
assert(g_app[5].minimized&&g_app[6].minimized);
assert(!wm_window_anim_active(&g_app[5])&&!wm_window_anim_active(&g_app[6]));
advance();assert(g_app[5].minimized&&g_app[6].minimized);
''')

    def test_focus_cycle_restores_closing_and_minimizing_windows(self):
        self.check(r'''
click_dock(5);click_dock(6);advance();
wm_window_anim_begin(&g_app[5],ANIM_WINDOW_MINIMIZE,300,450,48,48);
cycle_focus(-1);assert(g_focus==5&&!g_app[5].minimized);advance();assert(!g_app[5].minimized);
close_app(6);assert(g_closing[6]);cycle_focus(1);assert(g_focus==6&&!g_closing[6]);
advance();assert(g_app[6].open&&!g_app[6].minimized);
''')

    def test_language_launchers_restore_minimized_or_closing_vscode(self):
        self.check(r'''
int actions[]={ACT_PYTHON,ACT_CC,ACT_JAVA};
/* DevStudio 已移除: wm.c:471 将语言启动器统一映射到 vscode (act=5) */
for(int i=0;i<3;i++){
    launch(5);advance();wm_minimize_app(5);launch(actions[i]);
    assert(g_focus==5&&!g_app[5].minimized);
    close_app(5);launch(actions[i]);assert(!g_closing[5]&&g_app[5].open&&!g_app[5].minimized);
    advance();assert(g_app[5].open&&!g_app[5].minimized);
}
''')

    def test_magnified_icon_clicks_pass_through_launcher_overlays(self):
        self.check(r'''
gui_event_t ev={0};ev.type=EV_MOUSE_LEFT;ev.x=300;ev.y=420;hit_action=6;
g_start_open=1;assert(!h_start_menu(&ev)&&!g_start_open&&!menu_clicks);
assert(h_taskbar(&ev)&&g_app[6].open);
toolbox=1;assert(!h_toolbox(&ev)&&!toolbox&&!panel_clicks);
assert(h_taskbar(&ev)&&g_app[6].minimized);
ev.x=20;g_start_open=1;assert(h_start_menu(&ev)&&menu_clicks==1);
g_start_open=0;toolbox=1;assert(h_toolbox(&ev)&&panel_clicks==1);
''')

    def test_stale_dynamic_slot_does_not_create_phantom_app(self):
        self.check(r'''
for(int i=SYSGUI_FIRST_APP;i<NAPP;i++){
    click_dock(i);assert(!g_app[i].open&&g_focus==-1);
}
assert(!spawned&&!opened);
click_dock(ACT_TERMINAL);assert(spawned==1);
''')

    def test_title_minimize_without_animation_moves_focus_to_visible_window(self):
        self.check(r'''
click_dock(6);click_dock(3);advance();anim_set_enabled(0);
gui_event_t ev={0};ev.type=EV_MOUSE_LEFT;
ev.x=wm_win_btn_x(&g_app[3],1)+theme_get_metric(METRIC_WIN_CONTROL_RADIUS);
ev.y=g_app[3].y+WM_TITLE_H/2;
assert(h_window(&ev));assert(g_app[3].minimized&&g_focus==6);
assert(g_app[6].open&&!g_app[6].minimized&&!wm_window_anim_active(&g_app[3]));
''')

    def test_title_minimize_with_exhausted_animation_pool_moves_focus(self):
        self.check(r'''
click_dock(6);click_dock(3);advance();
for(int i=0;i<ANIM_POOL_SIZE;i++)assert(anim_create(ANIM_HOVER,1000)!=ANIM_INVALID);
gui_event_t ev={0};ev.type=EV_MOUSE_LEFT;
ev.x=wm_win_btn_x(&g_app[3],1)+theme_get_metric(METRIC_WIN_CONTROL_RADIUS);
ev.y=g_app[3].y+WM_TITLE_H/2;
assert(h_window(&ev));assert(g_app[3].minimized&&g_focus==6);
advance();assert(g_app[3].minimized&&g_focus==6);
''')


if __name__ == "__main__":
    unittest.main()

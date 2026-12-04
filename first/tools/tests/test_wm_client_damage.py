"""Execute WM mouse capture and blur-damage helpers extracted from production."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c


ROOT = pathlib.Path(__file__).resolve().parents[2]
WM = (ROOT / "user/wm.c").read_text(encoding="utf-8")


def extract(name):
    match = re.search(r"^static\s+\w+\s+" + name + r"\s*\(", WM, re.M)
    if not match:
        raise AssertionError(f"Missing WM helper: {name}")
    opening = WM.index("{", match.start())
    depth, end = 1, opening + 1
    while depth:
        depth += (WM[end] == "{") - (WM[end] == "}")
        end += 1
    return WM[match.start():end]


MOUSE = r'''
#include <assert.h>
#include <string.h>
#include "window.h"
#include "mouse.h"
#include "event_queue.h"
#include "sysgui.h"
app_t g_app[NAPP];
static int g_client_mouse_capture=-1,g_drag=-1,g_start_open,g_ctx_open;
static int g_closing[NAPP],g_resize_edges,g_force_redraw;
static int toolbox_open,sidebar_open,dock_menu,top_menu=-1;
static int calls,last_app,last_x,last_y,last_down,downs,ups,focused,maxz=20;
#define TASKBAR_Y 440
int toolbox_is_visible(void){return toolbox_open;}
int sidebar_is_open(void){return sidebar_open;}
int taskbar_context_is_open(void){return dock_menu;}
int desktop_topbar_menu_get(void){return top_menu;}
int win_hit(app_t* a,int x,int y,int* hit) {
    if(x<a->x || y<a->y || x>=a->x+a->w || y>=a->y+a->h)return 0;
    *hit=y<a->y+20?HT_TITLE:HT_CLIENT;return 1;
}
int safe_callback_on_mouse(app_t* a,int x,int y,int down) {
    calls++;last_app=(int)(a-g_app);last_x=x;last_y=y;last_down=down;
    if(down)downs++;else ups++;return 1;
}
void wm_set_focus(int index){focused=index;}
int wm_next_z(void){return ++maxz;}
void wm_toggle_maximize(app_t* a){(void)a;}
void wm_restore_normal(app_t* a){(void)a;}
static void wm_minimize_app(int index){g_app[index].minimized=1;}
void wm_set_drag(int index){g_drag=index;}
void wm_set_drag_offset(int x,int y){(void)x;(void)y;}
static void close_app(int index){g_app[index].open=0;}
int taskbar_item_center(int index,int* x,int* y){(void)index;(void)x;(void)y;return 0;}
anim_id_t wm_window_anim_begin(app_t* a,anim_type_t type,int x,int y,int w,int h) {
    (void)a;(void)type;(void)x;(void)y;(void)w;(void)h;return ANIM_INVALID;
}
static void open_app(int index,int z) {
    g_app[index]=(app_t){0};g_app[index].open=1;g_app[index].z=z;
    g_app[index].x=30;g_app[index].y=40;g_app[index].w=200;g_app[index].h=120;
}
''' + extract("h_window") + "\n" + extract("wm_client_mouse_update")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class WmClientMouseTests(unittest.TestCase):
    def check(self, body):
        run_c(MOUSE + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_capture_delivers_release_outside_window_and_allows_repeated_clicks(self):
        self.check(r'''
open_app(13,5);gui_event_t press={0};press.type=EV_MOUSE_LEFT;press.x=60;press.y=80;
mouse_state_t prev={0},current={0};prev.x=60;prev.y=80;prev.left=1;
for(int i=0;i<3;i++) {
    assert(h_window(&press)==1 && g_client_mouse_capture==13 && focused==13);
    assert(last_down==1 && last_app==13);
    current=prev;current.x=500;current.y=300;wm_client_mouse_update(&current,&prev);
    assert(last_down==1 && last_x==500 && g_client_mouse_capture==13);
    prev=current;current.left=0;wm_client_mouse_update(&current,&prev);
    assert(last_down==0 && last_app==13 && last_x==500 && last_y==300);
    assert(g_client_mouse_capture==-1);
    int before=calls;prev=current;wm_client_mouse_update(&current,&prev);assert(calls==before);
    prev.x=60;prev.y=80;prev.left=1;
}
assert(ups==3 && downs==6);
''')

    def test_capture_release_is_not_lost_when_overlay_opens(self):
        self.check(r'''
open_app(13,5);g_client_mouse_capture=13;toolbox_open=sidebar_open=dock_menu=g_start_open=1;
mouse_state_t prev={0},current={0};prev.x=current.x=80;prev.y=current.y=90;prev.left=1;
wm_client_mouse_update(&current,&prev);
assert(calls==1 && last_app==13 && !last_down && g_client_mouse_capture==-1);
''')

    def test_hidden_or_closed_capture_is_discarded_without_callback(self):
        self.check(r'''
mouse_state_t prev={0},current={0};current.x=500;current.y=300;prev=current;prev.left=1;
for(int mode=0;mode<3;mode++) {
    open_app(13,5);g_closing[13]=0;g_client_mouse_capture=13;
    if(mode==0)g_app[13].open=0;
    if(mode==1)g_app[13].minimized=1;
    if(mode==2)g_closing[13]=1;
    wm_client_mouse_update(&current,&prev);assert(!calls && g_client_mouse_capture==-1);
}
''')

    def test_hover_respects_z_order_client_area_and_builtin_occlusion(self):
        self.check(r'''
open_app(13,5);open_app(14,7);
mouse_state_t prev={0},current={0};prev.x=50;prev.y=80;current.x=60;current.y=80;
wm_client_mouse_update(&current,&prev);assert(calls==1 && last_app==14 && !last_down);
open_app(3,9);wm_client_mouse_update(&current,&prev);assert(calls==1);
g_app[3].minimized=1;g_app[14].minimized=1;
wm_client_mouse_update(&current,&prev);assert(calls==2 && last_app==13);
current.y=45;wm_client_mouse_update(&current,&prev);assert(calls==2);
current.y=80;current.left=1;wm_client_mouse_update(&current,&prev);assert(calls==2);
current.left=0;prev=current;wm_client_mouse_update(&current,&prev);assert(calls==2);
''')

    def test_hover_is_blocked_by_every_overlay_and_active_window_drag(self):
        self.check(r'''
open_app(13,5);mouse_state_t prev={0},current={0};prev.x=50;prev.y=80;current.x=60;current.y=80;
int* overlays[]={&g_start_open,&toolbox_open,&sidebar_open,&g_ctx_open,&dock_menu};
for(int i=0;i<5;i++) {
    *overlays[i]=1;wm_client_mouse_update(&current,&prev);assert(!calls);*overlays[i]=0;
}
top_menu=0;wm_client_mouse_update(&current,&prev);assert(!calls);top_menu=-1;
g_drag=13;wm_client_mouse_update(&current,&prev);assert(!calls);g_drag=-1;
wm_client_mouse_update(&current,&prev);assert(calls==1 && last_app==13);
''')


BLUR = r'''
#include <assert.h>
#include "compositor.h"
#define VGA_W 640
#define SCREEN_H 480
#define SIDEBAR_SPAN 100
static int blur=4,sidebar_open,toolbox_open,count,invalidations;
static rect_t regions[DIRTY_REGION_MAX],box={180,120,160,140},invalidated[8];
int theme_get_blur_radius(void){return blur;}
int sidebar_is_open(void){return sidebar_open;}
int toolbox_is_visible(void){return toolbox_open;}
void toolbox_rect(int* x,int* y,int* w,int* h){*x=box.x;*y=box.y;*w=box.w;*h=box.h;}
int compositor_get_regions(rect_t* out,int max){int n=count<max?count:max;for(int i=0;i<n;i++)out[i]=regions[i];return n;}
void compositor_invalidate(int x,int y,int w,int h) {
    assert(invalidations<8);invalidated[invalidations++]=(rect_t){x,y,w,h};
    if(count<DIRTY_REGION_MAX)regions[count++]=(rect_t){x,y,w,h};
}
''' + extract("wm_expand_blur_damage")


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class WmBlurDamageTests(unittest.TestCase):
    def check(self, body):
        run_c(BLUR + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_only_intersecting_visible_blur_panels_expand(self):
        self.check(r'''
sidebar_open=toolbox_open=1;count=1;regions[0]=(rect_t){185,130,2,2};
wm_expand_blur_damage();assert(invalidations==1);
assert(invalidated[0].x==180 && invalidated[0].y==120 && invalidated[0].w==160 && invalidated[0].h==140);
count=1;invalidations=0;regions[0]=(rect_t){550,20,1,1};wm_expand_blur_damage();
assert(invalidations==1 && invalidated[0].x==540 && invalidated[0].y==0);
assert(invalidated[0].w==100 && invalidated[0].h==480);
count=1;invalidations=0;regions[0]=(rect_t){0,0,5,5};wm_expand_blur_damage();assert(!invalidations);
''')

    def test_no_blur_hidden_panels_and_touching_edges_do_not_expand(self):
        self.check(r'''
sidebar_open=toolbox_open=1;count=1;regions[0]=(rect_t){0,0,640,480};blur=0;
wm_expand_blur_damage();assert(!invalidations);blur=-1;wm_expand_blur_damage();assert(!invalidations);
blur=4;sidebar_open=toolbox_open=0;wm_expand_blur_damage();assert(!invalidations);
sidebar_open=toolbox_open=1;regions[0]=(rect_t){340,120,200,140};
wm_expand_blur_damage();assert(!invalidations); /* touches both panel edges, intersects neither */
count=0;wm_expand_blur_damage();assert(!invalidations);
''')


if __name__ == "__main__":
    unittest.main()

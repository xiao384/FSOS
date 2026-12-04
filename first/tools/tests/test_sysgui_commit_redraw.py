"""Run the actual graphics server with host memory, paging and display adapters."""
from pathlib import Path
import shutil
import unittest
from test_gui_framework import run_c

ROOT = Path(__file__).resolve().parents[2]

ADAPTERS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define FSOS_CPU_H
static int irq_depth;
static uint64_t irq_save(void){return irq_depth++;}
static void irq_restore(uint64_t f){irq_depth=(int)f;}
#include "sysgui.c"
int gfx_width(void){return 640;}
int gfx_height(void){return 480;}
int desktop_topbar_h(void){return 24;}
app_t g_app[NAPP];
static int caller=8,dead,focus,allocs,frees,fail_alloc,map_calls,fail_map;
static uintptr_t mapped[2048];
static int invalidations,last_x,last_y,last_w,last_h,commit_during_invalidate;
static uint8_t framebuffer[64][64];
static int destroy_during_blit;
int sched_current_pid(void){return caller;}
int sched_is_dead(int pid){(void)pid;return dead;}
void* kmalloc(size_t n){if(fail_alloc){fail_alloc=0;return 0;}void*p=malloc(n);assert(p);memset(p,0xA5,n);allocs++;return p;}
void kfree(void*p){if(p){frees++;free(p);}}
int paging_map_4k(uint64_t va,uint64_t pa,uint64_t flags){
    /* W^X: 共享表面是纯数据缓冲, 内核现以 RW|NX 映射 (PG_USER|PG_RW|PG_NX)。 */
    assert(!(va&4095)&&!(pa&4095)&&flags==(PG_USER|PG_RW|PG_NX));
    if(++map_calls==fail_map)return -1;
    assert(va>=USER_SURFACE_BASE&&va<USER_SURFACE_BASE+sizeof(mapped)/sizeof(mapped[0])*4096);
    mapped[(va-USER_SURFACE_BASE)/4096]=(uintptr_t)pa;return 0;
}
int paging_unmap_4k(uint64_t va){mapped[(va-USER_SURFACE_BASE)/4096]=0;return 0;}
int theme_get_metric(metric_token_t id){(void)id;return 32;}
void wm_constrain(app_t*a){(void)a;}
int wm_next_z(void){return 1;}
void wm_set_focus(int idx){focus=idx;}
int wm_get_focus(void){return focus;}
void wm_close_app(int idx){g_app[idx].open=0;sysgui_on_wm_closed(idx-SYSGUI_FIRST_APP);}
void syslog(int level,const char*fmt,...){(void)level;(void)fmt;}
int gfx_clip_intersects(int x0,int y0,int x1,int y1){(void)x0;(void)y0;(void)x1;(void)y1;return 1;}
void gfx_blit_idx(int x,int y,int w,int h,const uint8_t*p){
    if(destroy_during_blit){destroy_during_blit=0;assert(!sysgui_destroy(0));}
    for(int yy=0;yy<h;yy++)for(int xx=0;xx<w;xx++){
        assert(x+xx>=0&&x+xx<64&&y+yy>=0&&y+yy<64);
        framebuffer[y+yy][x+xx]=p[yy*w+xx];
    }
}
void compositor_invalidate(int x,int y,int w,int h){
    assert(!irq_depth);invalidations++;last_x=x;last_y=y;last_w=w;last_h=h;
    if(commit_during_invalidate){commit_during_invalidate=0;g_wins[0].surf[0]++;assert(!sysgui_commit(0));}
}
static void create(int width,int height){
    uint64_t va;int32_t win;
    assert(!sysgui_create(width,height,"test",&va,&win)&&win==0&&va==USER_SURFACE_BASE);
}
static void finish(void){
    if(g_wins[0].used)assert(!sysgui_destroy(0));
    sysgui_flush_commits();assert(allocs==frees);assert(!irq_depth);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class SysguiCommitRedrawTests(unittest.TestCase):
    def run_server(self, main):
        run_c(ADAPTERS + "\nint main(void){sysgui_init();" + main + "finish();return 0;}\n",
              ["user/ui_layout.c"])

    def test_slot_cannot_be_reused_until_previous_window_animation_finishes(self):
        self.run_server(r'''
create(30,18);assert(!sysgui_commit(0));sysgui_flush_commits();
assert(!sysgui_destroy(0));
/* Model an asynchronous WM close: the surface is gone before the window. */
g_app[13].open=1;sysgui_flush_commits();assert(!g_wins[0].snap_raw);
for(int i=1;i<SYSGUI_MAX_WINDOWS;i++){g_wins[i].used=1;g_wins[i].pid=caller;}
uint64_t va=0;int32_t win=-1;int before=allocs;
assert(sysgui_create(30,18,"new",&va,&win)==-1 && allocs==before);
/* Only completion of the old window lifecycle makes the slot reusable. */
g_app[13].open=0;g_app[13].snap_region=SNAP_LEFT_HALF;
assert(!sysgui_create(30,18,"new",&va,&win) && win==0);
assert(g_app[13].snap_region==SNAP_NONE);
''')

    def test_unchanged_frames_do_not_repaint_and_cursor_damage_is_local(self):
        self.run_server(r'''
create(30,18);memset(g_wins[0].surf,3,540);
assert(!sysgui_commit(0));assert(g_wins[0].dirty&&!g_wins[0].snap&&!invalidations);
sysgui_flush_commits();assert(invalidations==1&&!g_wins[0].dirty);
assert(last_x==70&&last_y==80&&last_w==30&&last_h==18);
uint8_t* displayed=g_wins[0].snap;
assert(!sysgui_commit(0));sysgui_flush_commits();assert(invalidations==1);
g_wins[0].surf[4*30+6]=9;assert(!sysgui_commit(0));
assert(displayed[4*30+6]==3);
sysgui_flush_commits();assert(invalidations==2&&last_x==76&&last_y==84&&last_w==1&&last_h==1);
assert(g_wins[0].snap[4*30+6]==9);
caller=7;assert(sysgui_commit(0)==-1);caller=8;
assert(sysgui_commit(-1)==-1&&sysgui_commit(4)==-1);
''')

    def test_queued_damage_survives_minimize_and_commit_during_invalidation(self):
        self.run_server(r'''
create(30,18);assert(!sysgui_commit(0));sysgui_flush_commits();
g_app[13].minimized=1;
g_wins[0].surf[1]=3;assert(!sysgui_commit(0));
g_wins[0].surf[33]=5;assert(!sysgui_commit(0));sysgui_flush_commits();
assert(invalidations==1&&g_wins[0].dirty);
g_app[13].minimized=0;sysgui_flush_commits();
assert(last_x==71&&last_y==80&&last_w==3&&last_h==2);
g_wins[0].surf[4]=6;assert(!sysgui_commit(0));commit_during_invalidate=1;
sysgui_flush_commits();assert(g_wins[0].dirty);
sysgui_flush_commits();assert(!g_wins[0].dirty&&last_w==1&&last_h==1);
sysgui_on_wm_closed(0);assert(sysgui_commit(0)==-1&&sysgui_resize(0,40,20)==-1);
''')

    def test_scaled_damage_and_clipped_blit_preserve_source_stride(self):
        self.run_server(r'''
create(4,3);for(int i=0;i<12;i++)g_wins[0].surf[i]=(uint8_t)(i+1);
assert(!sysgui_commit(0));sysgui_flush_commits();
sysgui_slot_draw(0,0,0,2,3);
assert(framebuffer[0][0]==1&&framebuffer[1][0]==5&&framebuffer[2][1]==10);
g_app[13].w=30;g_app[13].h=56;
g_wins[0].surf[5]=99;assert(!sysgui_commit(0));sysgui_flush_commits();
assert(last_x==73&&last_y==83&&last_w==2&&last_h==2);
''')

    def test_resize_failure_restores_old_mappings_and_success_keeps_displayed_frame(self):
        self.run_server(r'''
create(100,50);memset(g_wins[0].surf,7,5000);
assert(!sysgui_commit(0));sysgui_flush_commits();
uint8_t* old_surf=g_wins[0].surf;uint8_t* old_snap=g_wins[0].snap;
uintptr_t page0=mapped[0],page1=mapped[1];
fail_map=map_calls+3;assert(sysgui_resize(0,200,100)==-1);
assert(g_wins[0].surf==old_surf&&g_wins[0].snap==old_snap&&g_wins[0].w==100);
assert(mapped[0]==page0&&mapped[1]==page1&&mapped[2]==0);
assert(old_surf[4999]==7&&old_snap[4999]==7);
assert(!sysgui_resize(0,200,100));assert(g_wins[0].snap==old_snap);
assert(g_wins[0].surf[0]==7&&g_wins[0].surf[200]==7&&g_wins[0].surf[100]==0);
assert(!sysgui_commit(0));assert(g_wins[0].snap==old_snap);
sysgui_flush_commits();assert(g_wins[0].snap_w==200&&g_wins[0].snap_h==100);
assert(!sysgui_resize(0,20,20));for(int i=1;i<5;i++)assert(!mapped[i]);
''')

    def test_partial_create_and_allocation_failure_leave_no_user_mapping(self):
        self.run_server(r'''
int32_t win;uint64_t va;fail_map=2;
assert(sysgui_create(100,100,"fail",&va,&win)==-1);
assert(!mapped[0]&&!mapped[1]&&!g_wins[0].used&&allocs==frees);
create(30,18);for(int i=540;i<4096;i++)assert(g_wins[0].surf[i]==0);
fail_alloc=1;uint8_t* old=g_wins[0].surf;
assert(sysgui_resize(0,80,60)==-1&&g_wins[0].surf==old);
''')

    def test_destroy_revokes_mapping_but_defers_display_buffer_until_wm_flush(self):
        self.run_server(r'''
create(4,3);memset(g_wins[0].surf,17,12);assert(!sysgui_commit(0));sysgui_flush_commits();
uint8_t* displayed=g_wins[0].snap;destroy_during_blit=1;
sysgui_slot_draw(0,0,0,4,3);
assert(!mapped[0]&&!g_wins[0].used&&g_wins[0].snap==displayed);
assert(framebuffer[2][3]==17);sysgui_flush_commits();assert(!g_wins[0].snap);
create(4,3);
''')

    def test_input_queue_coalesces_motion_and_resize_and_never_loses_close(self):
        self.run_server(r'''
create(30,18);fsos_gui_event_t events[EVQ_LEN];
for(int i=1;i<=60;i++)sysgui_notify_resize(0,30+i,18+i);
assert(sysgui_poll(0,events,32)==1&&events[0].type==FSOS_EV_RESIZE&&events[0].a==90);
for(int i=0;i<60;i++)sysgui_slot_mouse(0,70+i,80,0);
assert(sysgui_poll(0,events,32)==1&&events[0].a==59);
sysgui_slot_mouse(0,72,83,1);sysgui_slot_mouse(0,72,83,0);
assert(sysgui_poll(0,events,32)==2&&events[0].type==FSOS_EV_MOUSE_DOWN&&events[1].type==FSOS_EV_MOUSE_UP);
for(int i=0;i<128;i++)sysgui_slot_key(0,0x10000+i);
for(int batch=0;batch<4;batch++){
    assert(sysgui_poll(0,events,32)==32);
    for(int i=0;i<32;i++)assert(events[i].type==FSOS_EV_KEY&&events[i].a==0x10000+batch*32+i);
}
sg_push(0,FSOS_EV_MOUSE_MOVE,1,2,0);
for(int i=0;i<EVQ_LEN-2;i++)sysgui_slot_key(0,'a');
sysgui_slot_key(0,'z');
assert(sysgui_poll(0,events,EVQ_LEN)==EVQ_LEN-1&&events[0].type==FSOS_EV_KEY&&events[EVQ_LEN-2].a=='z');
for(int i=0;i<EVQ_LEN+10;i++)sysgui_slot_key(0,'a');sysgui_on_wm_closed(0);
int n=sysgui_poll(0,events,EVQ_LEN);assert(n==EVQ_LEN-1&&events[n-1].type==FSOS_EV_CLOSE);
''')

    def test_desktop_checks_commits_before_dirty_decision(self):
        wm = (ROOT / "user/wm.c").read_text(encoding="utf-8")
        self.assertLess(wm.index("sysgui_flush_commits();"), wm.index("int dirty = compositor_has_dirty()"))

    def test_full_key_queue_delivers_latest_resize_after_older_keys(self):
        self.run_server(r'''
create(30,18);fsos_gui_event_t events[EVQ_LEN];
for(int i=0;i<EVQ_LEN-1;i++)sysgui_slot_key(0,0x1000+i);
sysgui_notify_resize(0,100,80);sysgui_notify_resize(0,120,90);
assert(sysgui_poll(0,events,32)==32);
for(int i=0;i<32;i++)assert(events[i].type==FSOS_EV_KEY&&events[i].a==0x1000+i);
sysgui_slot_key(0,'z');
int n=sysgui_poll(0,events,EVQ_LEN);assert(n==225);
for(int i=0;i<223;i++)assert(events[i].type==FSOS_EV_KEY&&events[i].a==0x1020+i);
assert(events[223].type==FSOS_EV_RESIZE&&events[223].a==120&&events[223].b==90);
assert(events[224].type==FSOS_EV_KEY&&events[224].a=='z');
assert(!sysgui_poll(0,events,EVQ_LEN));
''')

    def test_resize_barrier_survives_motion_eviction_and_critical_release(self):
        self.run_server(r'''
create(30,18);fsos_gui_event_t events[EVQ_LEN];
sg_push(0,FSOS_EV_MOUSE_MOVE,1,2,0);
for(int i=0;i<EVQ_LEN-2;i++)sysgui_slot_key(0,'a');
sysgui_notify_resize(0,100,80);sysgui_slot_key(0,'z');
sg_push(0,FSOS_EV_MOUSE_UP,0,0,0);
int n=sysgui_poll(0,events,EVQ_LEN);assert(n==EVQ_LEN);
assert(events[n-3].type==FSOS_EV_RESIZE&&events[n-3].a==100);
assert(events[n-2].type==FSOS_EV_KEY&&events[n-2].a=='z');
assert(events[n-1].type==FSOS_EV_MOUSE_UP);
''')

    def test_resize_order_tracks_latest_geometry_and_separates_mouse_motion(self):
        self.run_server(r'''
create(30,18);fsos_gui_event_t events[EVQ_LEN];
sg_push(0,FSOS_EV_MOUSE_MOVE,1,2,0);sysgui_notify_resize(0,100,80);
sg_push(0,FSOS_EV_MOUSE_MOVE,3,4,0);
assert(sysgui_poll(0,events,EVQ_LEN)==3);
assert(events[0].type==FSOS_EV_MOUSE_MOVE&&events[0].a==1);
assert(events[1].type==FSOS_EV_RESIZE&&events[1].a==100);
assert(events[2].type==FSOS_EV_MOUSE_MOVE&&events[2].a==3);
sysgui_slot_key(0,'a');sysgui_notify_resize(0,110,90);sysgui_slot_key(0,'b');
sysgui_notify_resize(0,120,100);sysgui_slot_key(0,'c');
assert(sysgui_poll(0,events,EVQ_LEN)==4);
assert(events[0].a=='a'&&events[1].a=='b');
assert(events[2].type==FSOS_EV_RESIZE&&events[2].a==120&&events[2].b==100);
assert(events[3].type==FSOS_EV_KEY&&events[3].a=='c');
''')


if __name__ == "__main__":
    unittest.main()

"""Real framebuffer writes: damage clipping and presentation must preserve neighbors."""
import shutil
import unittest

from test_gui_framework import run_c


GFX = r'''
#include <assert.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#define GFX_HOST_TEST 1
#include "kernel/drivers/gfx.c"
static unsigned char back_mem[8192], front_mem[8192], baseline[8192], reference[8192];
static int allocations;
void* kmalloc(size_t n) {allocations++;return malloc(n);}
void kfree(void* p) {free(p);}
size_t kheap_used(void) {return 0;}
size_t kheap_free_total(void) {return 0;}
uint32_t get_ticks(void) {return 0;}
static void setup(int bytes) {
    g_w=g_buf_w=24;g_h=g_buf_h=20;g_bpp_bytes=bytes;g_bpp=bytes*8;
    g_pitch=g_buf_pitch=24*bytes+8;g_scale=1;g_off_x=g_off_y=0;g_lfb=bytes!=1;
    g_rsize=bytes==2?5:8;g_rshift=bytes==2?11:16;g_gshift=bytes==2?5:8;g_bshift=0;
    g_back=back_mem+32;g_front=front_mem+32;g_back_need=g_buf_pitch*g_buf_h;
    for(size_t i=0;i<sizeof back_mem;i++)back_mem[i]=(unsigned char)(i*73+29);
    memset(front_mem,0xa5,sizeof front_mem);gfx_reset_clip();allocations=0;
    memcpy(baseline,back_mem,sizeof baseline);
}
static void compare_clip(int x0,int y0,int x1,int y1) {
    for(size_t i=0;i<sizeof back_mem;i++) {
        int off=(int)i-32,y=off/g_buf_pitch,col=off%g_buf_pitch;
        int inside=off>=0 && y>=y0 && y<=y1 && col>=x0*g_bpp_bytes && col<(x1+1)*g_bpp_bytes;
        assert(back_mem[i]==(inside?reference[i]:baseline[i]));
    }
}
static void check_present(int x0,int y0,int x1,int y1) {
    for(size_t i=0;i<sizeof front_mem;i++) {
        int off=(int)i-32,y=off/g_buf_pitch,col=off%g_buf_pitch;
        int inside=off>=0 && y>=y0 && y<=y1 && col>=x0*g_bpp_bytes && col<(x1+1)*g_bpp_bytes;
        assert(front_mem[i]==(inside?back_mem[i]:0xa5));
    }
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class GfxDamageTests(unittest.TestCase):
    def check(self, body):
        run_c(GFX + "\nint main(void){\n" + body + "\nreturn 0;}\n", [], stub_gfx=False)

    def test_empty_clip_is_noop_for_clear_fill_and_alpha_in_all_formats(self):
        self.check(r'''
for(int bytes=1;bytes<=4;bytes*=2)for(int empty=0;empty<3;empty++) {
    setup(bytes);gfx_set_clip(5,4,15,12);
    if(empty==0)gfx_set_clip(100,100,110,110);
    if(empty==1)gfx_set_clip(10,10,5,5);
    if(empty==2)gfx_set_clip(-20,-20,-1,-1);
    assert(!gfx_clip_intersects(0,0,23,19));
    gfx_clear_rgb(225,173,43);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_clear_idx(15);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_fill_rgb(-4,-4,30,30,225,173,43);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_fill_idx(-4,-4,30,30,15);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_fill_rgb_alpha(0,0,23,19,225,173,43,192);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_fill_round_rgb_alpha(0,0,23,19,5,225,173,43,192);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_fill_round_rgb_aa(0,0,23,19,5,225,173,43);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    gfx_blur_rgb(0,0,23,19,3);assert(!memcmp(back_mem,baseline,sizeof back_mem));
    assert(!allocations);
}
''')

    def test_partial_clear_and_fill_preserve_pixels_and_padding_outside_clip(self):
        self.check(r'''
for(int bytes=1;bytes<=4;bytes*=2)for(int op=0;op<4;op++) {
    setup(bytes);
    if(op==0)gfx_clear_rgb(120,80,230);
    if(op==1)gfx_clear_idx(12);
    if(op==2)gfx_fill_rgb(-4,-4,30,30,120,80,230);
    if(op==3)gfx_fill_idx(-4,-4,30,30,12);
    memcpy(reference,back_mem,sizeof reference);memcpy(back_mem,baseline,sizeof back_mem);
    gfx_set_clip(3,4,9,12);
    if(op==0)gfx_clear_rgb(120,80,230);
    if(op==1)gfx_clear_idx(12);
    if(op==2)gfx_fill_rgb(-4,-4,30,30,120,80,230);
    if(op==3)gfx_fill_idx(-4,-4,30,30,12);
    compare_clip(3,4,9,12);
}
''')

    def test_rounded_alpha_partial_redraw_matches_cropped_full_render(self):
        self.check(r'''
int radii[]={0,5,100};int clips[][4]={{3,2,8,7},{10,8,16,13},{17,12,23,19}};
for(int bytes=1;bytes<=4;bytes*=2)for(int r=0;r<3;r++)for(int c=0;c<3;c++) {
    setup(bytes);
    gfx_fill_round_rgb_alpha(1,1,22,18,radii[r],220,140,50,192);
    memcpy(reference,back_mem,sizeof reference);memcpy(back_mem,baseline,sizeof back_mem);
    gfx_set_clip(clips[c][0],clips[c][1],clips[c][2],clips[c][3]);
    gfx_fill_round_rgb_alpha(1,1,22,18,radii[r],220,140,50,192);
    compare_clip(clips[c][0],clips[c][1],clips[c][2],clips[c][3]);
}
''')

    def test_blur_reads_original_neighborhood_but_writes_only_clipped_pixels(self):
        self.check(r'''
for(int radius=1;radius<=8;radius+=7) {
    setup(4);gfx_blur_rgb(1,1,22,18,radius);
    assert(allocations==1);assert(memcmp(back_mem,baseline,sizeof back_mem));
    memcpy(reference,back_mem,sizeof reference);memcpy(back_mem,baseline,sizeof back_mem);
    gfx_set_clip(8,6,12,10);gfx_blur_rgb(1,1,22,18,radius);
    assert(allocations==2);compare_clip(8,6,12,10);
    memcpy(back_mem,baseline,sizeof back_mem);gfx_set_clip(0,0,0,0);
    gfx_blur_rgb(2,2,20,16,radius);
    assert(allocations==2 && !memcmp(back_mem,baseline,sizeof back_mem));
}
''')

    def test_present_rect_clamps_negative_coordinates_and_never_copies_row_padding(self):
        self.check(r'''
for(int bytes=1;bytes<=4;bytes*=2) {
    setup(bytes);gfx_flip_rect(3,4,7,5);check_present(3,4,9,8);
    memset(front_mem,0xa5,sizeof front_mem);
    gfx_flip_rect(-3,-2,8,6);check_present(0,0,4,3);
    memset(front_mem,0xa5,sizeof front_mem);
    gfx_flip_rect(21,18,INT_MAX,INT_MAX);check_present(21,18,23,19);
    memset(front_mem,0xa5,sizeof front_mem);
    gfx_flip_rect(INT_MIN,INT_MIN,INT_MAX,INT_MAX);
    gfx_flip_rect(INT_MAX,INT_MAX,INT_MAX,INT_MAX);
    gfx_flip_rect(0,0,0,20);gfx_flip_rect(0,0,24,-1);check_present(1,1,0,0);
    assert(!memcmp(back_mem,baseline,sizeof back_mem));
}
''')

    def test_present_full_and_rows_preserve_padding_and_guard_bytes(self):
        self.check(r'''
for(int bytes=1;bytes<=4;bytes*=2) {
    setup(bytes);gfx_flip();check_present(0,0,23,19);
    memset(front_mem,0xa5,sizeof front_mem);
    gfx_flip_rows(3,5);check_present(0,3,23,5);
}
''')


COMPOSITOR = r'''
#include <assert.h>
#include "compositor.h"
static int full_flips,rect_flips,full_draws,rect_draws;
static rect_t presented[32],drawn[32];
uint32_t get_ticks(void){return 0;}
uint32_t theme_get_revision(void){return 1;}
void surface_cache_init(int value){(void)value;}
void surface_cache_clear(void){}
int gfx_width(void){return 640;}
int gfx_height(void){return 480;}
int gfx_is_lfb(void){return 1;}
void gfx_flip(void){full_flips++;}
void gfx_flip_rect(int x,int y,int w,int h){assert(rect_flips<32);presented[rect_flips++]=(rect_t){x,y,w,h};}
static void draw(const rect_t* r){if(r)drawn[rect_draws++]=*r;else full_draws++;}
static void reset_counts(void){full_flips=rect_flips=full_draws=rect_draws=0;}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class CompositorDamageTests(unittest.TestCase):
    def check(self, body):
        run_c(COMPOSITOR + "\nint main(void){\n" + body + "\nreturn 0;}\n",
              ["user/compositor.c"])

    def test_partial_compose_presents_only_exact_rectangles_and_idle_never_flips(self):
        self.check(r'''
compositor_init(draw);compositor_compose();compositor_flip();
assert(full_draws==1 && full_flips==1 && !rect_flips);reset_counts();
compositor_invalidate(3,5,7,9);compositor_invalidate(300,200,5,4);
compositor_compose();assert(rect_draws==2 && !full_draws);
compositor_flip();assert(rect_flips==2 && !full_flips);
for(int i=0;i<2;i++) {
    assert(presented[i].x==drawn[i].x && presented[i].y==drawn[i].y);
    assert(presented[i].w==drawn[i].w && presented[i].h==drawn[i].h);
}
assert(presented[0].x==3 && presented[0].y==5 && presented[0].w==7 && presented[0].h==9);
reset_counts();compositor_flip();compositor_compose();compositor_flip();
assert(!rect_flips && !full_flips && !rect_draws && !full_draws);
''')

    def test_merged_clipped_damage_uses_one_rect_present_and_full_invalidation_uses_full_present(self):
        self.check(r'''
compositor_init(draw);compositor_compose();compositor_flip();reset_counts();
compositor_invalidate(-3,-2,8,6);compositor_invalidate(4,3,8,6);
compositor_compose();compositor_flip();assert(rect_flips==1 && !full_flips);
assert(presented[0].x==0 && presented[0].y==0 && presented[0].w==12 && presented[0].h==9);
reset_counts();compositor_invalidate_all();compositor_compose();compositor_flip();
assert(full_flips==1 && full_draws==1 && !rect_flips && !rect_draws);
''')


if __name__ == "__main__":
    unittest.main()

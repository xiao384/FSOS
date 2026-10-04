"""Exercise visible window controls through the real window renderer."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include "window.h"

app_t g_app[NAPP];
static int width=800,height=600,lfb=1;
static uint32_t now;
static uint8_t pixels[1200][2000];
int gfx_width(void){return width;}
int gfx_height(void){return height;}
int gfx_is_lfb(void){return lfb;}
uint32_t get_ticks(void){return now;}
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){(void)a;(void)x;(void)y;(void)w;(void)h;}
void gfx_pixel_idx(int x,int y,uint8_t c){
    assert(x>=0&&x<2000&&y>=0&&y<1200);pixels[y][x]=c;
}
void gfx_fill_idx(int l,int t,int r,int b,uint8_t c){
    for(int y=t;y<=b;y++)for(int x=l;x<=r;x++)gfx_pixel_idx(x,y,c);
}
/* Preserve palette identity in the RGB adapter. Rounded backgrounds can be
 * rectangular here: these contracts concern the symbols inside the circles. */
void gfx_idx_rgb(uint8_t c,uint8_t*r,uint8_t*g,uint8_t*b){*r=c;*g=0;*b=0;}
void gfx_fill_round_rgb_aa(int l,int t,int r,int b,int radius,uint8_t c,uint8_t g,uint8_t blue){
    (void)radius;(void)g;(void)blue;gfx_fill_idx(l,t,r,b,c);
}
void gfx_fill_round_idx(int l,int t,int r,int b,int radius,uint8_t c){
    (void)radius;gfx_fill_idx(l,t,r,b,c);
}
static void check_symbols(int x,int y,int maximized){
    int rad=theme_get_metric(METRIC_WIN_CONTROL_RADIUS);
    int spacing=theme_get_metric(METRIC_WIN_CONTROL_SPACING);
    int cx=x+theme_get_metric(METRIC_WIN_CONTROL_MARGIN_LEFT)+rad;
    int cy=y+WM_TITLE_H/2;
    uint8_t ink=theme_get_color_idx(COLOR_ON_STATUS);
    /* The close control has two diagonals, including its center. */
    assert(pixels[cy][cx]==ink);
    assert(pixels[cy-2][cx-2]==ink&&pixels[cy-2][cx+2]==ink);
    assert(pixels[cy+2][cx-2]==ink&&pixels[cy+2][cx+2]==ink);
    assert(pixels[cy-2][cx]!=ink&&pixels[cy][cx+2]!=ink);
    /* The middle control is a horizontal line without a vertical stroke. */
    cx+=2*rad+spacing;
    assert(pixels[cy][cx-2]==ink&&pixels[cy][cx]==ink&&pixels[cy][cx+2]==ink);
    assert(pixels[cy-1][cx]!=ink&&pixels[cy+1][cx]!=ink);
    /* The right control changes from a single frame to overlapping frames. */
    cx+=2*rad+spacing;
    int q=rad-3;
    assert(pixels[cy-q][cx+q]==ink&&pixels[cy+q][cx-q]==ink);
    if(maximized){
        assert(pixels[cy-q][cx-q]!=ink);
        assert(pixels[cy+q][cx+q]!=ink);
        assert(pixels[cy-q+2][cx-q]==ink);
    }else{
        assert(pixels[cy-q][cx-q]==ink&&pixels[cy+q][cx+q]==ink);
        assert(pixels[cy][cx]!=ink);
    }
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class WindowControlTests(unittest.TestCase):
    def test_symbols_remain_visible_in_all_themes_sizes_and_focus_states(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();
    for(int large=0;large<2;large++)for(lfb=0;lfb<2;lfb++){
        height=large?1080:600;width=large?1920:800;
        theme_init(lfb,large?4:2);
        assert(theme_get_font_h(FONT_TOKEN_BODY)==(large?24:16));
        for(int mode=0;mode<2;mode++){
            theme_set_mode(mode);
            uint8_t ink=theme_get_color_idx(COLOR_ON_STATUS);
            assert(ink!=theme_get_color_idx(COLOR_DANGER));
            assert(ink!=theme_get_color_idx(COLOR_WARNING));
            assert(ink!=theme_get_color_idx(COLOR_SUCCESS));
            for(int focus=0;focus<2;focus++)for(int max=0;max<2;max++){
                app_t a={0};a.name="Controls";a.x=40;a.y=60;a.w=320;a.h=240;a.maximized=max;
                memset(pixels,255,sizeof(pixels));
                wm_draw_window(&a,focus);
                check_symbols(a.x,a.y,max);
            }
        }
    }
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_click_targets_match_visible_bounds_and_preserve_order(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);
    for(int large=0;large<2;large++)for(int max=0;max<2;max++){
        height=large?1080:600;
        app_t a={0};a.x=40;a.y=60;a.w=320;a.h=240;a.maximized=max;
        int rad=theme_get_metric(METRIC_WIN_CONTROL_RADIUS),cy=a.y+WM_TITLE_H/2;
        for(int button=0;button<3;button++){
            int left=wm_win_btn_x(&a,button),right=left+2*rad;
            int expected=button==0?HT_CLOSE:button==1?HT_MIN:HT_MAX;
            for(int yy=cy-rad;yy<=cy+rad;yy++)for(int xx=left;xx<=right;xx++){
                int hit;assert(wm_hit_test(&a,xx,yy,&hit)&&hit==expected);
            }
            int points[4][2]={{left-1,cy},{right+1,cy},{left+rad,cy-rad-1},{left+rad,cy+rad+1}};
            for(int p=0;p<4;p++){
                int hit;assert(wm_hit_test(&a,points[p][0],points[p][1],&hit)&&hit==HT_TITLE);
            }
        }
    }
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_buttons_follow_animated_window_geometry(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);anim_init();
    app_t*a=&g_app[0];a->name="Animated";a->x=100;a->y=80;a->w=400;a->h=300;
    assert(wm_window_anim_begin(a,ANIM_WINDOW_OPEN,a->x,a->y,a->w,a->h)!=ANIM_INVALID);
    int first_x=0;
    for(int frame=0;frame<3;frame++){
        now=frame*50;
        int x,y,w,h;wm_window_anim_get_geom(a,&x,&y,&w,&h);
        if(frame==0){first_x=x;assert(x!=a->x&&y!=a->y);}
        else assert(x<first_x);
        memset(pixels,255,sizeof(pixels));wm_draw_window(a,1);check_symbols(x,y,0);
    }
    now=1000;anim_tick();wm_window_anim_tick();
    assert(!wm_window_anim_active(a));
    memset(pixels,255,sizeof(pixels));wm_draw_window(a,1);check_symbols(a->x,a->y,0);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])


if __name__ == "__main__":
    unittest.main()

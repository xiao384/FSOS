"""Settings categories remain visible and clickable after shrinking a window."""
import pathlib
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


ADAPTER = r'''
#include <assert.h>
#include <string.h>
#include "settings.c"
static unsigned char disk[512];
static int screen_h=480,category_mask;
int gfx_width(void){return 640;}int gfx_height(void){return screen_h;}
int gfx_is_lfb(void){return 1;}
int gfx_mode_count(void){return 0;}int gfx_mode_current(void){return 0;}
int gfx_mode_get(int i,gfx_mode_t*out){(void)i;(void)out;return -1;}
int ata_read_sectors(uint32_t l,uint8_t n,void*b){assert(l==LBA_SYSCONF&&n==1);memcpy(b,disk,512);return 0;}
int ata_write_sectors(uint32_t l,uint8_t n,const void*b){assert(l==LBA_SYSCONF&&n==1);memcpy(disk,b,512);return 0;}
void desktop_reboot(void){assert(0);}
void compositor_invalidate_all(void){}
void wm_relayout(void){}
int gfx_mode_runtime_switchable(void){return 0;}
int gfx_set_mode_runtime(uint16_t w,uint16_t h){(void)w;(void)h;return -1;}
void connectivity_open(void){}
void connectivity_draw(int v,int x,int y,int w,int h){(void)v;(void)x;(void)y;(void)w;(void)h;}
int connectivity_key(int v,int k){(void)v;(void)k;return 0;}
int connectivity_mouse(int v,int x,int y){(void)v;(void)x;(void)y;return 0;}
uint32_t get_ticks(void){return 0;}
int sandbox_policy_load(sandbox_policy_t*p){memset(p,0,sizeof(*p));return 1;}
void sandbox_itoa(uint32_t n,char*b){settings_itoa(n,b);}
int user_session(void){return 0;}const char*user_session_name(void){return "test";}
int user_verify(int i,const char*p){return 0;}int user_setpass(int i,const char*p){return 0;}int user_save(void){return 0;}
void cjk_ui_text_over(int x,int y,const char*s,uint8_t fg){(void)x;(void)y;(void)s;(void)fg;}
int cjk_ui_text_ellipsis(int x,int y,const char*s,int width,uint8_t fg,uint8_t bg){
    (void)fg;(void)bg;
    if(x<g_px+settings_sidebar()){
        assert(x>=g_px&&x+width<=g_px+settings_sidebar());
        assert(y>=g_py&&y+theme_get_font_h(FONT_TOKEN_BODY)<=g_py+g_ph);
        for(int i=0;i<N_CATEGORY;i++)if(!strcmp(s,categories[i])){
            category_mask|=1<<i;
            if(sidebar_rows()<N_CATEGORY)assert(y+theme_get_font_h(FONT_TOKEN_BODY)<=g_py+g_ph-settings_row());
        }
    }
    return 0;
}
static void draw_at(int w,int h){category_mask=0;settings_draw(10,20,w,h);}
static void page_click(int forward){
    assert(sidebar_rows()<N_CATEGORY);
    settings_on_mouse(g_px+(forward?settings_sidebar()*3/4:settings_sidebar()/4),g_py+g_ph-settings_row()/2,1);
}
'''
SOURCES = ["kernel/core/sysconf.c", "user/theme.c", "user/animation.c"]


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class SettingsSidebarTests(unittest.TestCase):
    def test_every_category_is_clickable_with_mouse_on_compact_pages(self):
        run_c(ADAPTER + r'''
int main(void){
    anim_init();
    for(int large=0;large<2;large++)for(int size=0;size<3;size++){
        screen_h=large?1080:480;theme_init(1,2);settings_open();
        int w=size?550:220,h=size==0?8+2*settings_row():size==1?170:240;
        draw_at(w,h);int seen=0;
        for(int page=0;page<N_CATEGORY;page++){
            int top=g_category_top,rows=sidebar_rows();
            seen|=category_mask;
            for(int slot=0;slot<rows;slot++){
                int cat=top+slot;
                assert(settings_on_mouse(g_px+settings_sidebar()/2,g_py+8+slot*settings_row()+4,1));
                assert(g_category==cat);draw_at(w,h);
            }
            if(top+rows>=N_CATEGORY)break;
            page_click(1);draw_at(w,h);assert(g_category_top>top);
        }
        assert(seen==((1<<N_CATEGORY)-1));
        int top=g_category_top;page_click(1);assert(g_category_top==top);
        for(int i=0;i<N_CATEGORY;i++){page_click(0);draw_at(w,h);}
        assert(g_category_top==0);page_click(0);assert(!g_category_top);
    }
    return 0;
}
''', SOURCES)

    def test_keyboard_selection_and_resize_keep_current_category_visible(self):
        run_c(ADAPTER + r'''
int main(void){
    theme_init(1,2);anim_init();settings_open();draw_at(550,300);
    assert(sidebar_rows()==N_CATEGORY&&!g_category_top);
    for(int cat=1;cat<N_CATEGORY;cat++)settings_on_key(KEY_TAB);
    assert(g_category==8);draw_at(220,80);
    assert(g_category_top<=8&&g_category_top+sidebar_rows()>8&&(category_mask&(1<<8)));
    for(int i=0;i<N_CATEGORY*2;i++){
        settings_on_key(KEY_TAB);draw_at(220,80);
        assert(category_mask&(1<<g_category));
    }
    draw_at(550,300);assert(!g_category_top&&category_mask==((1<<N_CATEGORY)-1));
    settings_close();settings_open();draw_at(220,80);assert(!g_category&&!g_category_top);
    return 0;
}
''', SOURCES)


    def test_safe_banner_only_when_safe(self):
        settings = (ROOT / "user/settings.c").read_text(encoding="utf-8")
        self.assertIn('safe?"安全显示模式：已忽略已保存偏好"', settings)
        self.assertIn('safe?"恢复已保存":"恢复安全"', settings)
        self.assertIn("ds.src==GFX_SRC_SHIFT", settings)
        self.assertIn("gfx_display_status(&ds)", settings)


if __name__ == "__main__":
    unittest.main()

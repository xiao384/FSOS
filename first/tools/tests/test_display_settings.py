"""Settings navigation and sector persistence use real production C code."""
import shutil
import unittest
from test_gui_framework import run_c

@unittest.skipUnless(shutil.which('gcc'), 'native GCC required')
class DisplaySettingsTests(unittest.TestCase):
    def test_navigation_save_restore_and_failed_write(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "settings.c"
static unsigned char disk[512];static int fail_write,writes,reboots;
int gfx_width(void){return 640;}int gfx_height(void){return 480;}
int gfx_is_lfb(void){return 1;}
int gfx_mode_count(void){return 12;}
int gfx_mode_current(void){return 0;}
int gfx_mode_get(int i,gfx_mode_t*out){if(i<0||i>=12)return -1;*out=(gfx_mode_t){0,(uint16_t)(640+i*80),(uint16_t)(480+i*60),32,0};return 0;}
int gfx_mode_find(uint16_t w,uint16_t h){for(int i=0;i<12;i++){gfx_mode_t m;gfx_mode_get(i,&m);if(m.width==w&&m.height==h)return i;}return -1;}
int gfx_mode_target_missing(gfx_mode_t*out){if(gfx_mode_find(1920,1080)>=0)return 0;if(out){out->mode_id=0;out->width=1920;out->height=1080;out->bpp=32;out->reserved=0;}return 1;}
int ata_read_sectors(uint32_t l,uint8_t n,void*b){assert(l==LBA_SYSCONF&&n==1);memcpy(b,disk,512);return 0;}
int ata_write_sectors(uint32_t l,uint8_t n,const void*b){assert(l==LBA_SYSCONF&&n==1);writes++;if(fail_write)return -1;memcpy(disk,b,512);return 0;}
void desktop_reboot(void){reboots++;}
void compositor_invalidate_all(void){}
void wm_relayout(void){}
int gfx_mode_runtime_switchable(void){return 0;}
int gfx_set_mode_runtime(uint16_t w,uint16_t h){(void)w;(void)h;return -1;}
void connectivity_open(void){}
void connectivity_draw(int b,int x,int y,int w,int h){}
int connectivity_key(int b,int k){return 0;}
int connectivity_mouse(int b,int x,int y){return 0;}
uint32_t get_ticks(void){return 0;}
int sandbox_policy_load(sandbox_policy_t*p){memset(p,0,sizeof(*p));return 1;}
void sandbox_itoa(uint32_t n,char*b){settings_itoa(n,b);}
int user_session(void){return 0;}const char*user_session_name(void){return "test";}
int user_verify(int i,const char*p){return 0;}int user_setpass(int i,const char*p){return 0;}int user_save(void){return 0;}
int main(void){
    theme_init(1,2);anim_init();settings_open();settings_draw(10,20,550,300);
    assert(sysconf()->magic==SYSCONF_MAGIC);assert(disk[0]==0x53&&disk[1]==0x46&&disk[2]==0x43&&disk[3]==0x50);
    settings_on_key(KEY_TAB);assert(g_category==1);
    settings_on_key(KEY_END);settings_draw(10,20,550,300);assert(g_disp_sel==12&&g_disp_top>0);
    settings_on_key(KEY_ENTER);assert(sysconf_disp_w()==0); // 1920x1080 未提供条目不可保存
    settings_on_key(KEY_HOME);for(int k=0;k<11;k++)settings_on_key(KEY_DOWN);
    settings_on_key(KEY_ENTER);assert(sysconf_disp_w()==1520&&sysconf_disp_h()==1140);
    assert(disk[26]==0xf0&&disk[27]==5&&disk[28]==0x74&&disk[29]==4&&disk[30]==32);
    fail_write=1;settings_on_key(KEY_HOME);settings_on_key(KEY_ENTER);assert(sysconf_disp_w()==1520);
    fail_write=0;settings_on_key(KEY_ENTER);assert(sysconf_disp_w()==640); // cancel pending mode
    settings_close();settings_open();assert(g_disp_sel==0);
    settings_draw(10,20,550,300);settings_on_mouse(20,20+8+settings_row()+2,1);assert(g_category==1);
    settings_on_mouse(200,20+3*settings_row()+settings_row()+2,1);assert(g_disp_sel==1);
    settings_on_mouse(200,20+300-2*settings_row()+2,1);assert(sysconf_disp_w()==720);
    settings_on_mouse(500,20+300-2*settings_row()+2,1);assert(sysconf_disp_w()==640);
    settings_on_key(KEY_END);settings_draw(10,20,550,200);assert(g_disp_top==12);
    int n=writes;assert(sysconf_save_disp(0,0,0)<0);assert(sysconf_save_disp(640,480,16)<0);assert(writes==n);
    assert(settings_on_key(KEY_ESC)==GUI_KEY_CLOSE);assert(!settings_is_open());
    settings_open();settings_draw(10,20,550,300);settings_on_mouse(20,20+8+6*settings_row()+2,1);
    settings_on_mouse(200,20+3*settings_row()+2,1);assert(!reboots);
    settings_on_mouse(200,20+3*settings_row()+2,1);assert(reboots==1);
    // Appearance is independent of display preferences and survives reinitialization.
    settings_close();settings_open();settings_draw(10,20,550,300);
    settings_on_key(KEY_ENTER);assert(theme_get_mode()==THEME_MODE_LIGHT);
    settings_on_key(KEY_DOWN);settings_on_key(KEY_ENTER);assert(theme_get_accent_choice()==1);
    settings_on_key(KEY_DOWN);settings_on_key(KEY_ENTER);assert(!anim_get_enabled());
    assert(sysconf()->ui_version==0xA1&&sysconf_disp_w()==640);
    theme_init(1,2);anim_init();settings_apply_preferences();
    assert(theme_get_mode()==THEME_MODE_LIGHT&&theme_get_accent_choice()==1&&!anim_get_enabled());
    fail_write=1;settings_on_key(KEY_HOME);appearance_change(0);
    assert(theme_get_mode()==THEME_MODE_DARK&&sysconf()->ui_mode==THEME_MODE_LIGHT);
    fail_write=0;theme_init(1,2);settings_apply_preferences();assert(theme_get_mode()==THEME_MODE_LIGHT);
    n=writes;assert(sysconf_save_ui(2,0,1)<0);assert(sysconf_save_ui(0,4,1)<0);assert(sysconf_save_ui(0,0,8)<0);assert(n==writes);
    return 0;
}
''', ['kernel/core/sysconf.c','user/theme.c','user/cjk.c','user/animation.c'])

if __name__=='__main__':unittest.main()

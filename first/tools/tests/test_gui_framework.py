"""Execute the real GUI logic with a tiny host framebuffer/clock adapter."""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def run_c(body, sources, stub_gfx=True):
    with tempfile.TemporaryDirectory(prefix="fsos-gui-") as directory:
        path = pathlib.Path(directory)
        # Drawing adapters are no-ops unless a test supplies a framebuffer spy.
        header = (ROOT / "kernel/drivers/gfx.h").read_text(encoding="utf-8")
        header = re.sub(r"/\*.*?\*/|//[^\n]*", "", header, flags=re.S)
        stubs = []
        if not stub_gfx:
            header = ""
        for ret, name, args in re.findall(r"\b(void|int|uint8_t|uint32_t)\s+(gfx_\w+)\s*\(([^;]*?)\)\s*;", header):
            if re.search(r"\b" + name + r"\s*\([^;]*?\)\s*\{", body):
                continue
            if name == "gfx_get_clip":
                stubs.append("void gfx_get_clip(int*a,int*x,int*y,int*r,int*b){*a=0;*x=*y=*r=*b=0;}")
            else:
                stubs.append(f"{ret} {name}({args}) {{" + ("" if ret == "void" else "return 0;") + "}")
        (path / "test.c").write_text('#include "gfx.h"\n' + body + "\n" + "\n".join(stubs), encoding="utf-8")
        command = [shutil.which("gcc"), "-std=c11", "-O1", "-ffunction-sections",
                   "-fdata-sections", "-I", str(ROOT / "user"), "-I", str(ROOT),
                   "-I", str(ROOT / "kernel/drivers"), "-I", str(ROOT / "kernel/core"),
                   str(path / "test.c"), *[str(ROOT / s) for s in sources],
                   "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections",
                   "-o", str(path / "test.exe")]
        result = subprocess.run(command, capture_output=True, encoding="utf-8", errors="replace")
        if result.returncode:
            raise AssertionError(result.stderr)
        result = subprocess.run([str(path / "test.exe")], capture_output=True,
                                encoding="utf-8", errors="replace", timeout=10)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestGuiFramework(unittest.TestCase):
    def test_actual_rounded_rectangles_are_mirror_symmetric(self):
        source = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")
        functions = []
        for name in ("gfx_fill_round_rgb_aa", "gfx_round_rect_rgb_aa"):
            start = source.index("void " + name + "(")
            end = source.index("\n}", start) + 2
            functions.append(source[start:end])
        run_c(r'''
#include <assert.h>
#include <string.h>
static int g_lfb=1;static unsigned char pixels[64][64];
static int round_r_clamp(int w,int h,int r){(void)w;(void)h;return r;}
static uint8_t rgb_to_idx(uint8_t r,uint8_t g,uint8_t b){(void)r;(void)g;(void)b;return 0;}
void gfx_pixel_rgb(int x,int y,uint8_t r,uint8_t g,uint8_t b){(void)g;(void)b;assert(x>=0&&x<64&&y>=0&&y<64);pixels[y][x]=r;}
void gfx_fill_rgb(int x,int y,int right,int bottom,uint8_t r,uint8_t g,uint8_t b){for(int yy=y;yy<=bottom;yy++)for(int xx=x;xx<=right;xx++)gfx_pixel_rgb(xx,yy,r,g,b);}
static void blend_px_logical(int x,int y,uint8_t r,uint8_t g,uint8_t b,int a){(void)r;(void)g;(void)b;pixels[y][x]=(unsigned char)(a*255/256);}
''' + "\n".join(functions) + r'''
int main(void){
    for(int stroke=0;stroke<2;stroke++){
        memset(pixels,0,sizeof(pixels));
        if(stroke)gfx_round_rect_rgb_aa(2,3,41,32,6,255,255,255);
        else gfx_fill_round_rgb_aa(2,3,41,32,6,255,255,255);
        for(int y=3;y<=32;y++)for(int x=2;x<=41;x++){
            assert(pixels[y][x]==pixels[y][43-x]);
            assert(pixels[y][x]==pixels[35-y][x]);
        }
    }
    return 0;
}
''', [])

    def test_editor_utf8_clipboard_undo_and_bounded_index(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "editor.c"
static int mods;
int gfx_height(void){return 1080;}int gfx_scale(void){return 1;}int gfx_font_scale(void){return 1;}
int kb_mods(void){return mods;}uint32_t get_ticks(void){return 0;}
void fs_init(void){}
int fs_list(char names[][FS_NAME_SZ],int max){(void)names;(void)max;return 0;}
int fs_read_in(uint32_t dir,const char*name,char*buf,int cap){(void)dir;(void)name;(void)cap;strcpy(buf,"a中文");return (int)strlen(buf);}
int fs_write(const char*name,const char*buf){(void)name;assert(strlen(buf)<512);return 0;}
int fs_write_in(uint32_t dir,const char*name,const char*buf){(void)dir;(void)name;(void)buf;return 0;}
int lang_launch(const char*a,const char*b,const char*c){(void)a;(void)b;(void)c;return 0;}
void startmenu_record_file(const char*n,uint32_t d){(void)n;(void)d;}
int main(void){
    theme_init(1,2);editor_open_file("test.txt");
    editor_key(KEY_END);assert(A()->pos==7);
    editor_key(KEY_LEFT);assert(A()->pos==4);
    editor_key(KEY_DEL);assert(!strcmp(A()->buf,"a中"));
    editor_key(26);assert(!strcmp(A()->buf,"a中文"));
    editor_key(1);editor_key(3);assert(!strcmp(gui_clipboard_get(),"a中文"));
    editor_key(24);assert(!A()->len);editor_key(22);assert(!strcmp(A()->buf,"a中文"));
    g_nf=FS_MAX_FILES;for(int i=0;i<g_nf;i++){memset(g_fnames[i],'x',FS_NAME_SZ-1);g_fnames[i][FS_NAME_SZ-1]=0;}
    write_index();
    editor_draw(100,80,600,300);
    g_tabx[0]=102;g_tabw[0]=100;editor_on_mouse(195,85,1);assert(g_ntabs==0);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/control.c"])

    def test_control_click_focus_radio_and_text_editing(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "control.h"
#include "kb.h"
int gfx_height(void){return 480;}
static int clicks,mods;
int kb_mods(void){return mods;}
static void clicked(control_t*c){(void)c;clicks++;}
int main(void){
    control_t a,b,c;focus_manager_init();
    control_init(&a,CTRL_BUTTON,1,0,0,100,30,"A");a.on_click=clicked;
    control_init(&b,CTRL_BUTTON,2,0,40,100,30,"B");b.enabled=0;
    control_init(&c,CTRL_BUTTON,3,0,80,100,30,"C");
    focus_manager_add(&a);focus_manager_add(&b);focus_manager_add(&c);
    focus_manager_next();assert(focus_manager_get()==&a);focus_manager_next();assert(focus_manager_get()==&c);
    mods=KB_MOD_SHIFT;control_on_key(&c,KEY_TAB);assert(focus_manager_get()==&a);
    control_on_mouse(&a,5,5,1);control_on_mouse(&a,105,5,0);assert(clicks==0);
    control_on_mouse(&a,5,5,1);control_on_mouse(&a,5,5,0);control_on_mouse(&a,5,5,0);assert(clicks==1);
    a.type=c.type=CTRL_RADIO;a.group=c.group=1;
    control_on_key(&a,KEY_ENTER);control_on_key(&c,KEY_ENTER);assert(!a.value&&c.value);
    char text[32]="a中文";control_t edit;control_init(&edit,CTRL_TEXTBOX,4,0,0,100,30,0);control_bind_text(&edit,text,sizeof(text));
    control_on_key(&edit,KEY_BS);assert(!strcmp(text,"a中"));
    control_on_key(&edit,3);control_on_key(&edit,24);assert(!text[0]);control_on_key(&edit,22);assert(!strcmp(text,"a中"));
    focus_manager_remove(&a);focus_manager_prev();assert(focus_manager_get()==&c);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/control.c"])

    def test_animation_reuse_final_frame_disable_and_clock_wrap(self):
        run_c(r'''
#include <assert.h>
#include "animation.h"
static uint32_t now;
uint32_t get_ticks(void){return now;}
int main(void){
    anim_init();anim_id_t old=anim_create(ANIM_WINDOW_OPEN,160);
    anim_cancel(old);anim_id_t fresh=anim_create(ANIM_WINDOW_CLOSE,160);
    assert(old!=fresh);anim_cancel(old);assert(anim_is_active(fresh));
    now=160;assert(anim_tick());assert(!anim_is_active(fresh));assert(!anim_tick());
    now=0xfffffff0u;fresh=anim_create(ANIM_HOVER,100);now=30;
    assert(anim_get_progress(fresh)>0&&anim_get_progress(fresh)<1000);
    anim_set_enabled(0);assert(anim_tick());assert(!anim_is_active(fresh));
    assert(anim_create(ANIM_WINDOW_OPEN,100)==ANIM_INVALID);
    anim_set_enabled(1);for(int i=0;i<ANIM_POOL_SIZE;i++)assert(anim_create(ANIM_HOVER,120)!=ANIM_INVALID);
    assert(anim_create(ANIM_HOVER,120)==ANIM_INVALID);
    return 0;
}
''', ["user/animation.c"])

    def test_menu_search_navigation_and_small_screen_geometry(self):
        run_c(r'''
#include <assert.h>
#include "startmenu.h"
#include "kb.h"
const startmenu_entry_t g_start[]={{"Files",6,10},{"Editor",5,6},{"Terminal",ACT_TERMINAL,4},{"Settings",3,14}};
const int g_nstart=4;
static int width=640,height=480;
int gfx_width(void){return width;}int gfx_height(void){return height;}
uint32_t get_ticks(void){return 100;}
const char* user_session_name(void){return "test";}
void draw_icon_big(int k,int x,int y,int s){(void)k;(void)x;(void)y;(void)s;}
void wm_launch_app(int a){(void)a;}
void vscode_open_file_in(const char*n,uint32_t d){(void)n;(void)d;}
int main(void){
    theme_init(1,2);anim_init();anim_set_enabled(0);
    startmenu_set_open(1);
    const char*q="terminal";while(*q)startmenu_on_key(*q++,0);
    assert(startmenu_on_key(KEY_ENTER,0)==ACT_TERMINAL);
    assert(startmenu_on_key(KEY_ESC,0)==STARTMENU_DISMISS);
    startmenu_set_open(0);startmenu_set_open(1);
    startmenu_on_key('!',0);assert(startmenu_on_key(KEY_ENTER,0)==STARTMENU_NONE);
    startmenu_on_key(KEY_UP,0);startmenu_on_key(KEY_DOWN,0);
    for(int small=0;small<2;small++){
        width=small?320:640;height=small?200:480;
        startmenu_set_open(0);startmenu_set_open(1);
        assert(startmenu_y0()>=0&&startmenu_y0()+startmenu_height()<WM_TASKBAR_Y);
        for(int i=0;i<4;i++){
            int x,y,w,h;startmenu_item_rect(i,&x,&y,&w,&h);
            if(w){assert(x>=0&&x+w<=width&&y>=0&&y+h<=WM_TASKBAR_Y);
                assert(startmenu_on_click(x+w/2,y+h/2)==g_start[i].act);}
        }
    }
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/startmenu.c", "user/animation.c"])

    def test_window_resize_maximize_and_hit_targets(self):
        run_c(r'''
#include <assert.h>
#include "window.h"
app_t g_app[NAPP];
static int width=640,height=480;
int gfx_width(void){return width;}
int gfx_height(void){return height;}
uint32_t get_ticks(void){return 0;}
void safe_callback_draw(app_t*a,int x,int y,int w,int h){(void)a;(void)x;(void)y;(void)w;(void)h;}
int desktop_topbar_h(void){return theme_get_metric(METRIC_TOPBAR_HEIGHT);}
int main(void){
    theme_init(1,2);anim_init();
    for(int res=0;res<3;res++){
        width=res==0?320:res==1?640:1920;height=res==0?200:res==1?480:1080;
        app_t a={0};a.x=30;a.y=30;a.w=300;a.h=200;wm_constrain(&a);
        int x=a.x,y=a.y,w=a.w,h=a.h,what;
        wm_toggle_maximize(&a);
        assert(a.x==0&&a.y==desktop_topbar_h()&&a.w==width&&a.h==WM_TASKBAR_Y-desktop_topbar_h());
        wm_toggle_maximize(&a);assert(a.x==x&&a.y==y&&a.w==w&&a.h==h);
        wm_resize(&a,HT_RESIZE_RIGHT|HT_RESIZE_BOTTOM,99999,99999);
        assert(a.x+a.w<=width&&a.y+a.h<=WM_TASKBAR_Y);
        wm_resize(&a,HT_RESIZE_LEFT|HT_RESIZE_TOP,99999,99999);
        assert(a.w>=240&&a.h>= ((WM_TASKBAR_Y-desktop_topbar_h())<160?(WM_TASKBAR_Y-desktop_topbar_h()):160));
        wm_hit_test(&a,a.x,a.y,&what);assert(what==(HT_RESIZE_LEFT|HT_RESIZE_TOP));
        for(int i=0;i<3;i++){
            assert(wm_hit_test(&a,wm_win_btn_x(&a,i)+10,a.y+WM_TITLE_H/2,&what));
            assert(what==(i==0?HT_CLOSE:i==1?HT_MIN:HT_MAX));
        }
    }
    g_app[1].open=1;g_app[1].z=10;g_app[2].open=1;g_app[2].z=20;
    wm_focus_top();assert(wm_get_focus()==2);
    g_app[2].minimized=1;wm_focus_top();assert(wm_get_focus()==1);
    return 0;
}
''', ["user/theme.c", "user/cjk.c", "user/window.c", "user/animation.c"])

    def test_font_measurement_and_clipped_utf8(self):
        run_c(r'''
#include <assert.h>
#include "theme_api.h"
#include "cjk.h"
static int height=480, right=-1;
int gfx_height(void){return height;}
int gfx_font_scale(void){return 3;}
void gfx_pixel_idx(int x,int y,unsigned char c){(void)y;(void)c;if(x>right)right=x;}
void gfx_fill_idx(int x,int y,int r,int b,unsigned char c){(void)x;(void)y;(void)b;(void)c;if(r>right)right=r;}
void gfx_blit_idx(int x,int y,int w,int h,const unsigned char*c){(void)h;(void)c;int r=x+w-1;if(r>right)right=r;}
int main(void){
    theme_init(1,2);
    assert(cjk_ui_text_w("A中文9")==48);
    for(int mode=0;mode<2;mode++){
        height=mode?1080:480;
        int aw=theme_get_font_w(FONT_TOKEN_ASCII);
        int cw=theme_get_font_h(FONT_TOKEN_BODY);
        assert(cjk_ui_text_w("A中文9")==2*aw+2*cw);
        for(int width=0;width<160;width++){
            right=-1;
            int used=cjk_ui_text_ellipsis(0,0,"A中文9abcdefghijklmnopqrstuvwxyz",width,1,0);
            assert(used<=width && right<width);
            right=-1;
            used=cjk_ui_text_ellipsis_over(0,0,"中文中文中文中文",width,1);
            assert(used<=width && right<width);
        }
        right=-1;cjk_ui_text(0,0,"A中文9",1,0);
        assert(right==cjk_ui_text_w("A中文9")-1);
    }
    assert(cjk_text_w("A中文9")==48);
    for(int width=0;width<80;width++){
        right=-1;int used=cjk_text_ellipsis(0,0,"A中文9abcdefgh",width,1,0);
        assert(used<=width&&right<width);
    }
    theme_init(0,1); assert(theme_get_blur_radius()==0);
    return 0;
}
''', ["user/theme.c", "user/cjk.c"])

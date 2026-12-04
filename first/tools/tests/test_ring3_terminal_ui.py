"""Execute the real ring3 terminal and drawing code with a syscall/display spy."""
import shutil
import unittest

from test_gui_framework import run_c


TERMINAL = r'''
#include <assert.h>
#include <string.h>
#include "userland/gui.h"
static uint64_t now_ms;
static int clears, texts, fills, commits, fill_x, fill_y, fill_w, fill_h;
static unsigned char fill_color;
static char painted[256][128];
static int painted_y[256];
static int64_t ticks_mock(void) { return now_ms; }
#define fsos_ticks ticks_mock
#define main terminal_unused_main
#include "userland/terminal.c"
#undef main
void gui_clear(gui_ctx_t* g,uint8_t c) {(void)g;(void)c;clears++;}
void gui_fill(gui_ctx_t* g,int x,int y,int w,int h,uint8_t c) {
    (void)g;fills++;fill_x=x;fill_y=y;fill_w=w;fill_h=h;fill_color=c;
}
void gui_text(gui_ctx_t* g,int x,int y,const char* s,uint8_t c) {
    (void)g;(void)x;(void)c;assert(texts<256);
    strncpy(painted[texts],s,127);painted[texts][127]=0;painted_y[texts++]=y;
}
void gui_commit(gui_ctx_t* g) {(void)g;commits++;}
int gui_open(gui_ctx_t* g,int w,int h,const char* title) {(void)g;(void)w;(void)h;(void)title;return -1;}
int gui_rgb(gui_ctx_t* g,int r,int green,int b) {(void)g;(void)r;(void)green;(void)b;return 0;}
int gui_poll(gui_ctx_t* g,fsos_gui_event_t* e,int n) {(void)g;(void)e;(void)n;return 0;}
int gui_resize(gui_ctx_t* g,int w,int h) {(void)g;(void)w;(void)h;return -1;}
void gui_delay_ms(int n) {(void)n;}
static void reset_spy(void) { clears=texts=fills=commits=0; }
static int saw(const char* s) {
    for(int i=0;i<texts;i++)if(!strcmp(painted[i],s))return 1;
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class Ring3TerminalUITests(unittest.TestCase):
    def check(self, body):
        run_c(TERMINAL + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_idle_and_cursor_blink_do_not_repaint_terminal_text(self):
        self.check(r'''
gui_ctx_t g={0};g.w=300;g.h=180;C_BG=2;C_PROMPT=7;
out_line("unchanged history",1);term_present(&g,0);
assert(clears==1 && texts==2 && commits==1);
reset_spy();term_present(&g,16);term_present(&g,499);
assert(!clears && !texts && !fills && !commits);
term_present(&g,500);
assert(!clears && !texts && fills==1 && commits==1);
assert(fill_w==7 && fill_h==1 && fill_color==C_BG);
reset_spy();term_present(&g,1000);
assert(!clears && !texts && fills==1 && fill_color==C_PROMPT);
''')

    def test_rapid_input_paints_one_row_once_and_editing_preserves_text(self):
        self.check(r'''
gui_ctx_t g={0};g.w=300;g.h=180;
out_line("history",1);term_present(&g,0);reset_spy();
for(int i=0;i<32;i++)term_key(&g,'a'+i%26,100);
term_present(&g,100);
assert(g_inlen==32 && g_inpos==32 && !clears && texts==1 && commits==1);
term_key(&g,TERM_KEY_HOME,101);term_key(&g,TERM_KEY_DEL,102);
term_key(&g,'Z',103);assert(g_input[0]=='Z' && g_input[1]=='b');
term_key(&g,TERM_KEY_END,104);term_key(&g,TERM_KEY_LEFT,105);
int old=g_inlen;char tail=g_input[g_inlen-1];term_key(&g,'\b',106);
assert(g_inlen==old-1 && g_input[g_inlen-1]==tail && !g_input[g_inlen]);
''')

    def test_long_command_has_its_own_cursor_cell_and_survives_full_buffer(self):
        self.check(r'''
gui_ctx_t g={0};g.w=84;g.h=40;
for(int i=0;i<200;i++)term_key(&g,'x',1);
assert(g_inlen==127 && g_inpos==127 && !g_input[127]);
term_present(&g,1);
assert(texts==1 && strlen(painted[0])==9);
assert(fill_x==2+9*8 && fill_w==7 && fill_x+fill_w<=g.w);
term_key(&g,TERM_KEY_HOME,2);term_present(&g,2);
assert(!strncmp(painted[texts-1],"fsos$ ",6));
''')

    def test_resize_reflows_stored_output_without_losing_text(self):
        self.check(r'''
gui_ctx_t g={0};g.w=164;g.h=50;
out_line("abcdefghijklmno",1);term_present(&g,0);
assert(saw("abcdefghijklmno"));
g.w=68;g_need_redraw|=TERM_CONTENT;reset_spy();term_present(&g,1);
assert(saw("abcdefgh") && saw("ijklmno"));
g.w=164;g_need_redraw|=TERM_CONTENT;reset_spy();term_present(&g,2);
assert(saw("abcdefghijklmno") && g_count==1);
''')

    def test_scrollback_clamps_and_typing_returns_to_latest_output(self):
        self.check(r'''
gui_ctx_t g={0};g.w=164;g.h=40;
out_line("oldest",1);out_line("two",1);out_line("three",1);
out_line("four",1);out_line("latest",1);term_present(&g,0);
assert(!saw("oldest") && saw("latest"));reset_spy();
for(int i=0;i<20;i++)term_key(&g,TERM_KEY_PGUP,1);
term_present(&g,1);assert(g_scroll==2 && saw("oldest") && !saw("latest"));
reset_spy();term_key(&g,'x',2);term_present(&g,2);
assert(g_scroll==0 && saw("latest") && g_inlen==1);
''')


GUI = r'''
#include <assert.h>
#include <limits.h>
#include <string.h>
#include "userland/gui.h"
static int destroyed, sleeps, resize_calls, fail_info, fail_resize;
static uint64_t slept;
static int64_t create_mock(uint32_t w,uint32_t h,const char* t) {(void)w;(void)h;(void)t;return 3;}
static int64_t info_mock(int64_t w,fsos_gui_info_t* out) {
    (void)w;if(fail_info)return -1;
    memset(out,0,sizeof *out);out->width=8;out->height=4;out->stride=10;return 0;
}
static int64_t destroy_mock(int64_t w) {assert(w==3);destroyed++;return 0;}
static int64_t palette_mock(uint8_t* rgb,uint32_t n) {(void)rgb;(void)n;return 0;}
static int64_t sleep_mock(uint64_t ns) {sleeps++;slept=ns;return 0;}
static int64_t resize_mock(int64_t w,int32_t width,int32_t height) {
    (void)w;(void)width;(void)height;resize_calls++;return fail_resize?-1:0;
}
#define fsos_gui_create create_mock
#define fsos_gui_info info_mock
#define fsos_gui_destroy destroy_mock
#define fsos_gui_palette palette_mock
#define fsos_nanosleep sleep_mock
#define fsos_gui_resize resize_mock
#include "userland/gui.c"
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class UserlandDrawingTests(unittest.TestCase):
    def check(self, body):
        run_c(GUI + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_fill_clips_extreme_rectangles_and_preserves_stride_padding(self):
        self.check(r'''
unsigned char pixels[48];memset(pixels,0xa5,sizeof pixels);
gui_ctx_t g={0};g.surf=pixels+4;g.w=8;g.h=4;g.stride=10;
gui_fill(&g,-2,-1,5,3,7);
for(int y=0;y<4;y++)for(int x=0;x<10;x++)
    assert(g.surf[y*10+x]==((y<2 && x<3)?7:0xa5));
gui_fill(&g,INT_MAX,INT_MAX,INT_MAX,INT_MAX,1);
gui_fill(&g,INT_MIN,INT_MIN,INT_MAX,INT_MAX,1);
gui_fill(&g,3,2,INT_MAX,INT_MAX,9);
for(int y=0;y<4;y++)for(int x=0;x<10;x++) {
    int expected=(y>=2 && x>=3 && x<8)?9:((y<2 && x<3)?7:0xa5);
    assert(g.surf[y*10+x]==expected);
}
assert(pixels[0]==0xa5 && pixels[3]==0xa5 && pixels[44]==0xa5 && pixels[47]==0xa5);
''')

    def test_failed_window_setup_releases_slot_and_nonpositive_delay_does_not_sleep(self):
        self.check(r'''
gui_ctx_t g;fail_info=1;
assert(gui_open(&g,8,4,"test")==-2 && g.win==-1 && destroyed==1);
gui_delay_ms(-1);gui_delay_ms(0);assert(!sleeps);
gui_delay_ms(16);assert(sleeps==1 && slept==16000000);
''')

    def test_resize_noop_and_failed_resize_preserve_client_geometry(self):
        self.check(r'''
gui_ctx_t g={0};g.win=3;g.w=8;g.h=4;g.stride=8;
assert(gui_resize(&g,8,4)==0 && !resize_calls);
fail_resize=1;assert(gui_resize(&g,16,9)==-1 && g.w==8 && g.h==4 && g.stride==8);
fail_resize=0;assert(gui_resize(&g,16,9)==0 && g.w==16 && g.h==9 && g.stride==16);
''')


if __name__ == "__main__":
    unittest.main()

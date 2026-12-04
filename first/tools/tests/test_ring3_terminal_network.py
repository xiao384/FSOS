"""Run native terminal parsing/rendering with a mock syscall boundary."""
import shutil
from pathlib import Path
import re
import unittest
from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <string.h>
#include "userland/fsos_syscall.h"
#include "userland/gui.h"
static int calls, op_seen, saw_body, saw_first, saw_last;
static int64_t result;
static int running;
static uint64_t cap_seen;
static char input_seen[512];
static int64_t mock_net(uint64_t op,const char* in,void* out,uint64_t cap) {
    assert(cap==4096);calls++;op_seen=(int)op;
    if(in)strcpy(input_seen,in);else input_seen[0]=0;
    if(result<0)return result;
    const char* text=op==FSOS_NET_HTTP?"fixture body\nsecond line":"e1000 10.0.2.15\n";
    memcpy(out,text,strlen(text));return (int64_t)strlen(text);
}
static int64_t mock_ticks(void) {return 0;}
static int64_t mock_puts(const char* s) {(void)s;return 0;}
static int64_t mock_shell(uint64_t op,void* data,uint64_t cap) {
 if(op==2)return running;
 cap_seen=cap;calls++;op_seen=(int)op;
 if(op==0)strcpy(input_seen,(const char*)data);
 if(op==4){assert(cap<sizeof(input_seen));memcpy(input_seen,data,cap);input_seen[cap]=0;return result<0?result:(int64_t)cap;}
 return result;
}
#define fsos_shell mock_shell
#define fsos_net mock_net
#define fsos_ticks mock_ticks
#define fsos_puts mock_puts
#define main terminal_unused_main
#include "userland/terminal.c"
#undef main
void gui_clear(gui_ctx_t* g,uint8_t c) {(void)g;(void)c;}
void gui_pixel(gui_ctx_t* g,int x,int y,uint8_t c) {(void)g;(void)x;(void)y;(void)c;}
void gui_fill(gui_ctx_t* g,int x,int y,int w,int h,uint8_t c) {(void)g;(void)x;(void)y;(void)w;(void)h;(void)c;}
void gui_commit(gui_ctx_t* g) {(void)g;}
int gui_open(gui_ctx_t* g,int w,int h,const char* title) {(void)g;(void)w;(void)h;(void)title;return -1;}
int gui_rgb(gui_ctx_t* g,int r,int green,int b) {(void)g;(void)r;(void)green;(void)b;return 0;}
int gui_poll(gui_ctx_t* g,fsos_gui_event_t* e,int n) {(void)g;(void)e;(void)n;return 0;}
int gui_resize(gui_ctx_t* g,int w,int h) {(void)g;(void)w;(void)h;return -1;}
void gui_delay_ms(int n) {(void)n;}
void gui_text(gui_ctx_t* g,int x,int y,const char* s,uint8_t c) {
    (void)g;(void)x;(void)y;(void)c;
    if(!strcmp(s,"first"))saw_first++;
    if(!strcmp(s,"last"))saw_last++;
    if(!strcmp(s,"fixture body"))saw_body++;
}
static int contains(const char* text) {
    for(int i=0;i<g_count;i++)if(strstr(g_lines[(g_head+TROWS-g_count+i)%TROWS],text))return 1;
    return 0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class Ring3TerminalNetworkTests(unittest.TestCase):
    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_terminal_window_request_fits_server_surface(self):
        root = Path(__file__).resolve().parents[2]
        client = (root / "userland/terminal.c").read_text(encoding="utf-8")
        server = (root / "user/sysgui.c").read_text(encoding="utf-8")
        requested = re.search(r'gui_open\(&g,\s*(\d+),\s*(\d+),\s*"FSOS Terminal"', client)
        self.assertIsNotNone(requested)
        for size, axis in zip(requested.groups(), ("W", "H")):
            maximum = re.search(r"#define\s+SURF_(?:CAP|MAX)_" + axis + r"\s+(\d+)", server)
            self.assertIsNotNone(maximum)
            self.assertGreater(int(size), 0)
            self.assertLessEqual(int(size), int(maximum.group(1)))

    def test_commands_reach_linux_shell_unchanged(self):
        self.check(r'''
term_exec("ls -l /home");assert(calls==1 && op_seen==0 && !strcmp(input_seen,"ls -l /home"));
term_exec("ping 10.0.2.2");assert(!strcmp(input_seen,"ping 10.0.2.2"));
term_exec("ssh user@host");assert(!strcmp(input_seen,"ssh user@host"));
term_exec("echo 'quoted text' | cat");assert(!strcmp(input_seen,"echo 'quoted text' | cat"));
int before=calls;term_exec("help");term_exec("clear");assert(calls==before);
result=-16;term_exec("sleep 10");assert(contains("running"));
''')

    def test_partial_and_wrapped_ring_render_correct_lines(self):
        self.check(r'''
gui_ctx_t g={0};g.w=480;g.h=40;
out_line("first",1);out_line("last",1);term_render(&g);assert(saw_first==1 && saw_last==1);
for(int i=0;i<TROWS+3;i++)out_line("fill",1);
out_line("last",1);saw_first=saw_last=0;term_render(&g);assert(!saw_first && saw_last==1);
g.h=1;term_render(&g);
''')

    def test_running_program_receives_raw_lines_including_local_command_names(self):
        self.check(r'''
running=1;
term_exec("  echo '$HOME'  ");
assert(op_seen==4 && !strcmp(input_seen,"  echo '$HOME'  \n"));
assert(cap_seen==strlen(input_seen));
int old_count=g_count;
term_exec("clear");assert(op_seen==4 && !strcmp(input_seen,"clear\n") && g_count==old_count);
term_exec("help");assert(op_seen==4 && !strcmp(input_seen,"help\n") && g_count==old_count);
term_exec("exit");assert(op_seen==4 && !strcmp(input_seen,"exit\n"));
term_exec("");assert(op_seen==4 && cap_seen==1 && !strcmp(input_seen,"\n"));
''')

    def test_running_enter_sends_one_complete_line_and_clears_editor(self):
        self.check(r'''
gui_ctx_t g={0};g.w=300;g.h=180;running=1;
const char* text="cat /etc/hostname";
for(int i=0;text[i];i++)term_key(&g,text[i],100);
assert(calls==0 && g_inlen==(int)strlen(text));
term_key(&g,'\r',101);
assert(calls==1 && op_seen==4 && !strcmp(input_seen,"cat /etc/hostname\n"));
assert(g_inlen==0 && g_inpos==0 && !g_input[0]);
assert(contains("cat /etc/hostname") && (g_need_redraw&TERM_INPUT));
''')

    def test_rejected_stdin_reports_error_without_starting_another_process(self):
        self.check(r'''
running=1;result=-11;term_exec("pending");
assert(calls==1 && op_seen==4 && !strcmp(input_seen,"pending\n"));
assert(contains("Input not accepted"));
''')

    def test_ctrl_d_sends_eof_and_ctrl_c_cancels_without_inserting_text(self):
        self.check(r'''
gui_ctx_t g={0};g.w=300;g.h=180;running=1;
term_key(&g,4,1);
assert(calls==1 && op_seen==5 && cap_seen==0 && g_inlen==0);
term_key(&g,3,2);
assert(calls==2 && op_seen==3 && cap_seen==0 && contains("^C"));
assert(g_inlen==0 && g_inpos==0);
''')

    def test_ctrl_d_submits_pending_line_and_ctrl_c_discards_editing_buffer(self):
        self.check(r'''
gui_ctx_t g={0};g.w=300;g.h=180;running=1;
term_key(&g,'x',1);term_key(&g,'y',2);term_key(&g,4,3);
assert(calls==1 && op_seen==4 && !strcmp(input_seen,"xy\n"));
assert(!g_inlen && !g_inpos && !g_input[0]);
term_key(&g,'z',4);g_scroll=3;g_need_redraw=0;
term_key(&g,3,5);
assert(calls==2 && op_seen==3 && !g_inlen && !g_inpos && !g_input[0]);
assert(g_scroll==0 && (g_need_redraw&TERM_INPUT) && contains("^C"));
''')

    def test_native_terminal_forwards_exit_blank_and_ctrl_d_to_running_program(self):
        source = (Path(__file__).resolve().parents[2] / "user/terminal.c").read_text(encoding="utf-8")
        functions = []
        for name in ("void run_command(const char* line)", "int terminal_key(int k)"):
            start = source.index(name)
            functions.append(source[start:source.index("\n}", start) + 2])
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "kb.h"
#define TERM_INPUT_MAX 120
#define PROMPT "fsos$ "
#define COL_LGRAY 1
#define COL_LGREEN 2
#define COL_LRED 3
#define COL_WHITE 4
static int running=1, sends, eofs, cancels, launches;
static int g_term_open=1,g_inlen,g_scroll_lines,g_hist_pos,g_hist_cnt,g_nlines,g_term_rows_last=10;
static char g_input[121],g_hist_scratch[121],g_cmdhist[16][121],seen[256];
static void str_cpy(char*d,const char*s){strcpy(d,s);}
static int str_len(const char*s){return (int)strlen(s);}
static int str_cmp(const char*a,const char*b){return strcmp(a,b);}
static void buf_line(const char*s,int color){(void)s;(void)color;g_nlines++;}
static int linux_console_status(int owner){assert(!owner);return running;}
static int linux_console_input(int owner,const char*s,int n){assert(!owner);memcpy(seen,s,n);seen[n]=0;sends++;return n;}
static int linux_console_command(int owner,const char*s){(void)s;assert(!owner);launches++;return 100;}
static int linux_console_eof(int owner){assert(!owner);eofs++;return 0;}
static void linux_console_cancel(int owner){assert(!owner);cancels++;running=0;}
static void gui_clipboard_set(const char*s,int n){(void)s;(void)n;}
static const char* gui_clipboard_get(void){return "";}
static void terminal_append_input(const char*s){(void)s;}
static void pinyin_toggle(void){}
static int pinyin_active(void){return 0;}
static int pinyin_feed(int k){(void)k;return 0;}
static const char* pinyin_get_output(void){return "";}
static void hist_add(const char*s){(void)s;}
static void terminal_scroll_page(int d,int r){(void)d;(void)r;}
static void terminal_scroll_lines(int d,int r){(void)d;(void)r;}
''' + "\n".join(functions) + r'''
int main(void){
 strcpy(g_input,"exit");g_inlen=4;
 assert(terminal_key(KEY_ENTER)==1 && sends==1 && !strcmp(seen,"exit\n"));
 assert(!g_inlen && !g_input[0] && !launches);
 assert(terminal_key(KEY_ENTER)==1 && sends==2 && !strcmp(seen,"\n"));
 strcpy(g_input,"last");g_inlen=4;
 assert(terminal_key(4)==1 && sends==3 && !strcmp(seen,"last\n") && !eofs);
 assert(!g_inlen && terminal_key(4)==1 && eofs==1);
 strcpy(g_input,"stale");g_inlen=5;g_scroll_lines=3;
 assert(terminal_key(3)==1 && cancels==1 && !g_inlen && !g_input[0] && !g_scroll_lines);
 g_term_open=0;
 assert(terminal_key(3)==0 && terminal_key(4)==0 && cancels==1 && eofs==1);
 return 0;
}
''', [])

    def test_network_bytes_wrap_with_no_binary_nul_truncation(self):
        self.check(r'''
g_text_columns=8;out_bytes("123456789\0Z\r\n",13,1);
assert(contains("123456789.Z"));
assert(g_count==1); /* Stored text is reflowed at paint time, not truncated at the old width. */
''')


if __name__ == "__main__":
    unittest.main()

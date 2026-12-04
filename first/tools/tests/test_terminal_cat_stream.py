"""Run the production cat command with chunked files and read failures."""
import shutil
import unittest

from test_gui_framework import run_c
from test_ring3_terminal_ui import TERMINAL


FILES = r'''
static char file_data[16384];
static int file_size,file_pos,read_limit=71,fail_at=-1,closed;
static int64_t open_mock(const char* name){(void)name;file_pos=0;return 3;}
static int64_t read_mock(int64_t fd,void* dst,int64_t count){
    assert(fd==3&&count>0);
    if(fail_at>=0&&file_pos>=fail_at)return -5;
    if(count>read_limit)count=read_limit;
    if(count>file_size-file_pos)count=file_size-file_pos;
    memcpy(dst,file_data+file_pos,(size_t)count);file_pos+=(int)count;return count;
}
static int64_t close_mock(int64_t fd){assert(fd==3);closed++;return 0;}
#define fsos_open open_mock
#define fsos_read read_mock
#define fsos_close close_mock
'''

ADAPTER = TERMINAL.replace("#define main terminal_unused_main", FILES + "\n#define main terminal_unused_main")
ADAPTER += r'''
static int stored(const char* needle){
    for(int i=0;i<g_count;i++)if(strstr(g_lines[i],needle))return 1;
    return 0;
}
static int text_bytes(void){
    int n=0;for(int i=0;i<g_count;i++)n+=(int)strlen(g_lines[i]);return n;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TerminalCatStreamTests(unittest.TestCase):
    def check(self, body):
        run_c(ADAPTER + "\nint main(void){" + body + "return 0;}\n", [])

    def test_reads_past_2048_and_preserves_end_of_file(self):
        self.check(r'''
memset(file_data,'x',4096);file_size=4096;
for(int i=63;i<file_size;i+=64)file_data[i]='\n';
memcpy(file_data+4050,"FILE_END",8);do_cat("large.txt");
assert(file_pos==4096&&closed==1&&stored("FILE_END"));
assert(text_bytes()==4096-64);
''')

    def test_long_lines_cross_read_boundaries_without_losing_bytes(self):
        self.check(r'''
memset(file_data,'y',1500);file_size=1500;read_limit=37;
do_cat("long.txt");assert(file_pos==1500&&text_bytes()==1500&&closed==1);
assert(g_count==16);
''')

    def test_reports_read_failure_and_keeps_partial_output(self):
        self.check(r'''
memset(file_data,'p',300);file_size=300;read_limit=100;fail_at=100;
do_cat("broken.txt");assert(file_pos==100&&closed==1);
assert(stored("cat: read error")&&!stored("(empty)"));
assert(strlen(g_lines[0])==96&&strlen(g_lines[1])==4);
''')

    def test_initial_read_failure_is_not_reported_as_empty_file(self):
        self.check(r'''
fail_at=0;do_cat("broken.txt");
assert(closed==1&&stored("cat: read error")&&!stored("(empty)"));
''')

    def test_empty_crlf_and_exact_storage_width_lines(self):
        self.check(r'''
do_cat("empty.txt");assert(stored("(empty)")&&closed==1);
g_count=g_head=0;memset(g_lines,0,sizeof g_lines);
memset(file_data,'a',96);memcpy(file_data+96,"\r\nlast",6);file_size=102;
do_cat("crlf.txt");assert(g_count==2&&strlen(g_lines[0])==96&&!strcmp(g_lines[1],"last"));
''')

    def test_reads_entire_file_even_when_scrollback_limit_is_reached(self):
        self.check(r'''
for(int i=0;i<220;i++){file_data[i*2]='z';file_data[i*2+1]='\n';}
file_size=440;do_cat("many-lines.txt");
assert(file_pos==file_size&&g_count==TROWS&&closed==1);
assert(stored("scrollback limited to the last 100 rows"));
''')


if __name__ == "__main__":
    unittest.main()

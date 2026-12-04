"""Verify the real GUI text syscall branch against its public call number."""
import pathlib
import re
import shutil
import unittest
from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


class SyscallGuiDispatchTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "native GCC required")
    def test_gui_output_buffers_require_writable_pages_before_events_are_consumed(self):
        source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
        start = source.index("static int gui_writable_buffer(")
        helper = source[start:source.index("\n}", start) + 2]
        start = source.index("        case SYS_GUI_POLL:")
        branch = source[start:source.index("        case SYS_GUI_TEXT:", start)]
        limits = "\n".join(re.findall(r"^#define\s+SYS_.*$", source, re.M))
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "syscall.h"
#include "paging.h"
static int writable=1,calls;
int uaccess_ok(const void*p,unsigned long n){uint64_t v=(uintptr_t)p;return v>=USER_SPACE_START&&v+n>=v&&v+n<=USER_SPACE_START+8192;}
int64_t paging_query(uint64_t va,uint64_t*flags){
    *flags=PG_PRESENT|PG_USER|((writable||va==USER_SPACE_START)?PG_RW:0);return va;
}
int sysgui_poll(int32_t win,void*p,uint32_t n){assert(win==0&&p&&n==32);calls++;return 32;}
int sysgui_info(int32_t win,void*p){assert(win==0&&p);calls++;return 0;}
int sysgui_palette(void*p,uint32_t n){assert(p&&n==256);calls++;return 256;}
int sysgui_destroy(int32_t win){(void)win;return 0;}
''' + limits + "\n" + helper + r'''
static uint64_t dispatch(uint64_t num,uint64_t a1,uint64_t a2,uint64_t a3){
    switch(num){
''' + branch + r'''
    default:return (uint64_t)-1;}
}
int main(void){
    uint64_t page_end=USER_SPACE_START+4090;
    assert(dispatch(SYS_GUI_POLL,0,page_end,1000)==32&&calls==1);
    assert(dispatch(SYS_GUI_INFO,0,page_end,0)==0&&calls==2);
    assert(dispatch(SYS_GUI_PALETTE,page_end,1000,0)==256&&calls==3);
    writable=0;
    assert((int64_t)dispatch(SYS_GUI_POLL,0,page_end,1000)==-1&&calls==3);
    assert((int64_t)dispatch(SYS_GUI_INFO,0,page_end,0)==-1&&calls==3);
    assert((int64_t)dispatch(SYS_GUI_PALETTE,page_end,1000,0)==-1&&calls==3);
    assert((int64_t)dispatch(SYS_GUI_INFO,0,1,0)==-1&&calls==3);
    return 0;
}
''', [])

    def test_local_buffer_limits_do_not_redefine_public_syscall_numbers(self):
        public = (ROOT / "kernel/core/syscall.h").read_text(encoding="utf-8")
        source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
        names = lambda text: set(re.findall(r"^#define\s+(SYS_\w+)\s", text, re.M))
        self.assertEqual(names(public) & names(source), set())

    @unittest.skipUnless(shutil.which("gcc"), "native GCC required")
    def test_call_22_reaches_real_text_branch_and_checks_user_string(self):
        source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
        limits = "\n".join(re.findall(r"^#define\s+SYS_.*$", source, re.M))
        start = source.index("        case SYS_GUI_TEXT:")
        end = source.index("        case SYS_GUI_INJECT:", start)
        branch = source[start:end]
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "syscall.h"
static char user_text[256];
static int called;
long strnlen_user(const char* s,unsigned long max) {
    if(s!=user_text)return -1;
    assert(max<=sizeof user_text);
    for(unsigned long i=0;i<max;i++)if(!s[i])return i;
    return -1;
}
int copy_from_user(void* out,const void* s,unsigned long n) {
    assert(s==user_text && n<=sizeof user_text);memcpy(out,s,n);return 0;
}
int sysgui_text(int32_t window,int32_t x,int32_t y,uint32_t color,const char* s) {
    assert(window==3 && x==4 && y==5 && color==6);
    assert(!strcmp(s,user_text));called++;return 0;
}
''' + limits + r'''
static uint64_t dispatch(uint64_t num,uint64_t a1,uint64_t a2,uint64_t a3,uint64_t a4,uint64_t a5) {
    switch(num) {
''' + branch + r'''
        default:return (uint64_t)-1;
    }
}
int main(void) {
    assert(SYS_GUI_TEXT==22);
    strcpy(user_text,"network terminal text");
    assert(dispatch(22,3,4,5,6,(uintptr_t)user_text)==0 && called==1);
    assert((int64_t)dispatch(256,3,4,5,6,(uintptr_t)user_text)==-1 && called==1);
    assert((int64_t)dispatch(22,3,4,5,6,1)==-1 && called==1);
    memset(user_text,'X',sizeof user_text);
    assert((int64_t)dispatch(22,3,4,5,6,(uintptr_t)user_text)==-1 && called==1);
    user_text[255]=0;
    assert(dispatch(22,3,4,5,6,(uintptr_t)user_text)==0 && called==2);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()

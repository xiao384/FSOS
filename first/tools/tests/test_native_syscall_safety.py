"""Execute native syscall branches and real uaccess with controlled page permissions."""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


def source_branch(start, end):
    source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
    return source[source.index("        case " + start + ":"):source.index("        case " + end + ":")]


USER_MEMORY = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "paging.h"
static unsigned char user_memory[3*4096] __attribute__((aligned(4096)));
static uint64_t page_flags[3];
#undef USER_SPACE_START
#undef USER_SPACE_END
#define USER_SPACE_START ((uint64_t)(uintptr_t)user_memory)
#define USER_SPACE_END (USER_SPACE_START + sizeof user_memory)
int64_t paging_query(uint64_t va,uint64_t* flags) {
    if (va<USER_SPACE_START || va>=USER_SPACE_END) return -1;
    *flags=page_flags[(va-USER_SPACE_START)/4096];
    return va;
}
#include "uaccess.c"
static void reset_memory(void) {
    memset(user_memory,0x55,sizeof user_memory);
    for(int i=0;i<3;i++)page_flags[i]=PG_PRESENT|PG_USER|PG_RW;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class NativeSyscallSafetyTests(unittest.TestCase):
    def test_uaccess_distinguishes_read_and_write_and_rejects_whole_bad_span(self):
        run_c(USER_MEMORY + r'''
int main(void) {
    reset_memory();
    unsigned char kernel[32]; memset(kernel,0xAA,sizeof kernel);
    unsigned char* across=user_memory+4090;
    page_flags[1]&=~PG_RW;
    assert(uaccess_ok(across,sizeof kernel));
    assert(!uaccess_write_ok(across,sizeof kernel));
    assert(copy_from_user(kernel,across,sizeof kernel)==0);
    assert(kernel[0]==0x55 && kernel[31]==0x55);
    memset(kernel,0xAA,sizeof kernel);
    assert(copy_to_user(across,kernel,sizeof kernel)==-1);
    for(int i=0;i<32;i++)assert(across[i]==0x55); // no partial prefix write
    page_flags[1]|=PG_RW;
    assert(copy_to_user(across,kernel,sizeof kernel)==0);
    assert(across[0]==0xAA && across[31]==0xAA);
    for(int missing=0;missing<2;missing++) {
        page_flags[1]=missing?PG_PRESENT|PG_RW:PG_USER|PG_RW;
        assert(!uaccess_ok(across,32));
        assert(!uaccess_write_ok(across,32));
        assert(copy_from_user(kernel,across,32)==-1);
    }
    assert(!uaccess_write_ok(user_memory+sizeof user_memory-4,8));
    assert(!uaccess_ok((void*)(uintptr_t)(UINT64_MAX-3),8));
    assert(!uaccess_write_ok((void*)(uintptr_t)(USER_SPACE_START-1),1));
    assert(copy_to_user(0,0,0)==0); // zero bytes never dereferenced
    return 0;
}
''', [], stub_gfx=False)

    def test_read_and_list_reject_readonly_pages_before_advancing_file(self):
        source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
        limits = "\n".join(re.findall(r"^#define\s+SYS_.*$", source, re.M))
        branches = source_branch("SYS_READ", "SYS_CLOSE") + source_branch("SYS_LIST", "SYS_SPAWN")
        run_c(USER_MEMORY + r'''
#include "syscall.h"
#include "ramfs.h"
static int reads,lists;
int ramfs_read(int fd,void* out,int len) {
    assert(fd==3);reads++;memset(out,'r',len);return len;
}
int ramfs_list(char* out,int len) {lists++;memset(out,'l',len);return len;}
''' + limits + r'''
static uint64_t dispatch(uint64_t num,uint64_t a1,uint64_t a2,uint64_t a3) {
    switch(num) {
''' + branches + r'''
        default:return (uint64_t)-1;
    }
}
int main(void) {
    reset_memory();
    uintptr_t out=(uintptr_t)(user_memory+4090);
    page_flags[1]&=~PG_RW;
    assert((int64_t)dispatch(SYS_READ,3,out,32)==-1);
    assert((int64_t)dispatch(SYS_LIST,out,32,0)==-1);
    assert(reads==0 && lists==0 && user_memory[4090]==0x55);
    page_flags[1]|=PG_RW;
    assert(dispatch(SYS_READ,3,out,32)==32 && reads==1);
    assert(dispatch(SYS_LIST,out,32,0)==32 && lists==1);
    assert(user_memory[4090]=='l' && user_memory[4121]=='l');
    assert(dispatch(SYS_READ,3,0,0)==0 && reads==2);
    assert((int64_t)dispatch(SYS_LIST,0,0,0)==-1 && lists==1);
    return 0;
}
''', [], stub_gfx=False)

    def test_shell_max_length_and_output_rejection_preserve_session_state(self):
        source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
        start = source.index("static int gui_writable_buffer(")
        helper = source[start:source.index("\n}", start) + 2]
        run_c(USER_MEMORY + r'''
#include "syscall.h"
#include "linux_console.h"
static int commands,polls,cancels;
int sched_current_pid(void) {return 42;}
int linux_console_command(int owner,const char* input) {
    assert(owner==42 && strlen(input)==LINUX_CONSOLE_COMMAND_MAX);commands++;return 0;
}
int linux_console_poll(int owner,char* out,int len) {
    assert(owner==42 && len==16);polls++;memset(out,'x',len);return len;
}
int linux_console_status(int owner) {assert(owner==42);return 1;}
void linux_console_cancel(int owner) {assert(owner==42);cancels++;}
int linux_console_input(int owner,const char* p,int n) {assert(owner==42);return n;}
int linux_console_eof(int owner) {assert(owner==42);return 0;}
''' + helper + r'''
static uint64_t dispatch(uint64_t a1,uint64_t a2,uint64_t a3) {
    switch(SYS_SHELL) {
''' + source_branch("SYS_SHELL", "SYS_LINUX_EXEC") + r'''
    }
    return 0;
}
int main(void) {
    reset_memory();
    memset(user_memory,'a',LINUX_CONSOLE_COMMAND_MAX+1);
    assert((int64_t)dispatch(0,(uintptr_t)user_memory,0)==-14 && commands==0);
    user_memory[LINUX_CONSOLE_COMMAND_MAX]=0;
    assert(dispatch(0,(uintptr_t)user_memory,0)==0 && commands==1);
    assert((int64_t)dispatch(0,1,0)==-14 && commands==1);
    uintptr_t out=(uintptr_t)(user_memory+4090);
    page_flags[1]&=~PG_RW;
    assert((int64_t)dispatch(1,out,16)==-14 && polls==0);
    page_flags[1]|=PG_RW;
    assert((int64_t)dispatch(1,out,LINUX_CONSOLE_READ_MAX+1)==-22 && polls==0);
    assert(dispatch(1,out,16)==16 && polls==1);
    assert(dispatch(2,999,0)==1);
    assert(dispatch(3,999,0)==0 && cancels==1);
    assert((int64_t)dispatch(4,0,0)==0);
    assert((int64_t)dispatch(4,1,1)==-14);
    return 0;
}
''', [], stub_gfx=False)

    def test_brk_allocation_and_mapping_failures_rollback_only_new_pages(self):
        source = (ROOT / "kernel/core/syscall.c").read_text(encoding="utf-8")
        start = source.index("        case SYS_BRK:")
        branch = source[start:source.index("        // ---- Phase 2:", start)]
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "paging.h"
#include "syscall.h"
static uint64_t current_break=USER_HEAP_BASE, pages[16];
static int frames[32],live,alloc_calls,map_calls,fail_alloc,fail_map;
uint64_t sched_get_brk(void) {return current_break;}
void sched_set_brk(uint64_t value) {current_break=value;}
uint64_t pmm_alloc_frame(void) {
    if(++alloc_calls==fail_alloc)return 0;
    for(int i=1;i<32;i++)if(!frames[i]){frames[i]=1;live++;return i*4096ULL;}
    assert(0);return 0;
}
void pmm_free_frame(uint64_t pa) {assert(pa && frames[pa/4096]);frames[pa/4096]=0;live--;}
int paging_map_4k(uint64_t va,uint64_t pa,uint64_t flags) {
    assert(flags==(PG_USER|PG_RW|PG_OWNED|PG_NX));
    if(++map_calls==fail_map)return -1;
    int i=(va-USER_HEAP_BASE)/4096;
    assert(!pages[i]);pages[i]=pa;return 0;
}
int paging_unmap_4k(uint64_t va) {
    int i=(va-USER_HEAP_BASE)/4096;
    assert(pages[i]);pmm_free_frame(pages[i]);pages[i]=0;return 0;
}
static uint64_t dispatch(uint64_t a1) {
    switch(SYS_BRK) {
''' + branch + r'''
    }
    return 0;
}
int main(void) {
    uint64_t initial=USER_HEAP_BASE+4096+73;
    assert(dispatch(initial)==initial && live==2);
    uint64_t preserved[2]={pages[0],pages[1]};
    uint64_t request=USER_HEAP_BASE+6*4096;
    fail_alloc=alloc_calls+3; // fail after two successful new mappings
    assert((int64_t)dispatch(request)==-1);
    assert(current_break==initial && live==2);
    assert(pages[0]==preserved[0] && pages[1]==preserved[1]);
    for(int i=2;i<6;i++)assert(!pages[i]);
    fail_alloc=0;fail_map=map_calls+3;
    assert((int64_t)dispatch(request)==-1);
    assert(current_break==initial && live==2);
    assert(pages[0]==preserved[0] && pages[1]==preserved[1]);
    for(int i=2;i<6;i++)assert(!pages[i]);
    fail_map=0;
    assert(dispatch(request)==request && live==6);
    assert(dispatch(initial)==initial && live==2);
    assert(dispatch(USER_HEAP_BASE)==USER_HEAP_BASE && live==0);
    assert(dispatch(0)==USER_HEAP_BASE);
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()

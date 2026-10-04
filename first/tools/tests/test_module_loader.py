"""Execute malformed-module and allocation-failure cleanup paths in C."""
import shutil
import unittest
import ast
import json
import re
from pathlib import Path
from test_gui_framework import run_c


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class ModuleLoaderTests(unittest.TestCase):
    def test_devstudio_c_and_java_templates_execute_in_real_interpreters(self):
        root = Path(__file__).resolve().parents[2]
        studio = (root / "user/devstudio.c").read_text(encoding="utf-8")
        for language, module in (("C", "cint"), ("J", "jvm")):
            source = ast.literal_eval(re.search(r"case '" + language + r"': return (\"(?:[^\"\\]|\\.)*\");", studio).group(1))
            run_c(r'''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "mod_abi.h"
extern int module_entry(const mod_syscalls_t*,const char*,const char*);
static char output[4096];static int used;
static void put(char c){if(used<4095)output[used++]=c;}
static void puts_buffer(const char*s){while(*s)put(*s++);}
static int poll(void){return 0;}
int main(void){
    mod_syscalls_t sc={0};sc.malloc=malloc;sc.free=free;sc.putc=put;sc.puts=puts_buffer;sc.poll=poll;
    assert(module_entry(&sc,''' + json.dumps(source) + r''',"sample")==0);
    assert(strstr(output,"_OK"));return 0;
}
''', ["modules/" + module + "_mod.c"])

    def test_invalid_header_crc_io_and_partial_allocation_cleanup(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#define IO_H
static void outb(uint16_t port,uint8_t c){(void)port;(void)c;}
#include "module.c"
static unsigned char disk[8192],mapped_memory[8192];
static int frames,maps,fail_alloc,reads,fail_read;
uint32_t get_ticks(void){return 0;}
void*kmalloc(size_t n){(void)n;return 0;}void kfree(void*p){(void)p;}
int fs_read(const char*n,char*b,int c){(void)n;(void)b;(void)c;return 0;}
int fs_write(const char*n,const char*b){(void)n;(void)b;return 0;}
int fs_list(char n[][FS_NAME_SZ],int max){(void)n;(void)max;return 0;}
int ata_read_sectors(uint32_t lba,uint8_t count,void*dest){(void)lba;reads++;if(reads==fail_read)return -1;memcpy(dest,disk,count*512);return 0;}
uint64_t pmm_alloc_frame(void){if(fail_alloc&&frames==1)return 0;frames++;return (uint64_t)frames*4096;}
void pmm_free_frame(uint64_t frame){(void)frame;frames--;}
int paging_map_4k(uint64_t va,uint64_t pa,uint64_t flags){(void)va;(void)pa;assert(flags==(PG_RW|PG_OWNED));maps++;return 0;}
int paging_unmap_4k(uint64_t va){(void)va;maps--;frames--;return 0;}
int main(void){
    mod_header_t*h=(mod_header_t*)disk;
    assert(do_load("C",(uintptr_t)mapped_memory,1,0,0)==-4);assert(!frames&&!maps);
    h->magic=MOD_MAGIC;h->version=MOD_ABI_VERSION;h->entry_off=32;h->size=0xffffffff;
    assert(do_load("C",(uintptr_t)mapped_memory,1,0,0)==-5);assert(!frames&&!maps);
    h->size=5000;h->crc32=1;fail_alloc=1;memset(mapped_memory,0xcc,sizeof(mapped_memory));
    assert(do_load("C",(uintptr_t)mapped_memory,1,0,0)==-3);assert(!frames&&!maps);
    for(int i=0;i<4096;i++)assert(mapped_memory[i]==0);
    fail_alloc=0;reads=0;fail_read=2;
    assert(do_load("C",(uintptr_t)mapped_memory,1,0,0)==-3);assert(!frames&&!maps);
    reads=0;fail_read=0;
    assert(do_load("C",(uintptr_t)mapped_memory,1,0,0)==-6);assert(!frames&&!maps);
    return 0;
}
''', [])

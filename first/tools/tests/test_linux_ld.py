import unittest
from test_gui_framework import run_c


LD_STUBS = r'''
#include <stdarg.h>
#include "linux_elf_loader.h"
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
#ifndef CUSTOM_BLOB_EXISTS
int linux_blob_exists(const char* path) { (void)path; return 1; }
#endif
int linux_blob_open(const char* path, linux_blob_t* out) { (void)path; (void)out; return -2; }
void linux_blob_close(linux_blob_t* b) { (void)b; }
uint64_t linux_blob_size(const linux_blob_t* b) { (void)b; return 0; }
int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* out) { (void)b; (void)out; return -1; }
int linux_elf_map_segments(linux_blob_t* b, const linux_elf_info_t* info,
                           uint64_t base, uint64_t* out_entry) {
    (void)b; (void)info; (void)base; (void)out_entry; return -1;
}
'''


class TestLinuxLd(unittest.TestCase):
    def test_relocate_relative(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    uint64_t image[4] = {0, 0, 0, 0};
    linux_ld_rela_t rela[2];
    rela[0].r_offset = 0; rela[0].r_type = R_X86_64_RELATIVE; rela[0].r_sym = 0; rela[0].r_addend = 0x1000;
    rela[1].r_offset = 16; rela[1].r_type = R_X86_64_RELATIVE; rela[1].r_sym = 0; rela[1].r_addend = 0x2000;
    int rc = linux_ld_relocate(0x400000, image, rela, 2, 0, 0);
    assert(rc == 0);
    assert(image[0] == 0x401000);
    assert(image[2] == 0x402000);
    return 0;
}
''', [], stub_gfx=True)

    def test_relocate_64_and_32(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    uint64_t image[4] = {0, 0, 0, 0};
    uint64_t symtab[2] = {0, 0x7FFF1234};
    linux_ld_rela_t rela[2];
    rela[0].r_offset = 0; rela[0].r_type = R_X86_64_64; rela[0].r_sym = 1; rela[0].r_addend = 0x100;
    rela[1].r_offset = 8; rela[1].r_type = R_X86_64_32; rela[1].r_sym = 1; rela[1].r_addend = 0;
    int rc = linux_ld_relocate(0, image, rela, 2, symtab, 2);
    assert(rc == 0);
    assert(image[0] == 0x7FFF1334);
    assert((uint32_t)image[1] == (uint32_t)0x7FFF1234);
    return 0;
}
''', [], stub_gfx=True)

    def test_relocate_jump_slot(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    uint64_t image[2] = {0, 0};
    uint64_t symtab[2] = {0, 0x12345678};
    linux_ld_rela_t rela[1];
    rela[0].r_offset = 0; rela[0].r_type = R_X86_64_JUMP_SLOT; rela[0].r_sym = 1; rela[0].r_addend = 0;
    int rc = linux_ld_relocate(0, image, rela, 1, symtab, 2);
    assert(rc == 0);
    assert(image[0] == 0x12345678);
    return 0;
}
''', [], stub_gfx=True)

    def test_relocate_glob_dat(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    uint64_t image[1] = {0};
    uint64_t symtab[2] = {0, 0xAABBCCDD};
    linux_ld_rela_t rela[1];
    rela[0].r_offset = 0; rela[0].r_type = R_X86_64_GLOB_DAT; rela[0].r_sym = 1; rela[0].r_addend = 0x10;
    int rc = linux_ld_relocate(0, image, rela, 1, symtab, 2);
    assert(rc == 0);
    assert(image[0] == 0xAABBCCED);
    return 0;
}
''', [], stub_gfx=True)

    def test_dep_add_and_find(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    int idx = linux_ld_add_dep("libc.so.6", 0x400000, 0x100000);
    assert(idx >= 0);
    int found = linux_ld_find_dep("libc.so.6");
    assert(found == idx);
    assert(linux_ld_find_dep("libm.so.6") == -1);
    int dup = linux_ld_add_dep("libc.so.6", 0x500000, 0x200000);
    assert(dup == -17);
    return 0;
}
''', [], stub_gfx=True)

    def test_dep_max_limit(self):
        run_c(r'''
#include <assert.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
static void make_name(char* buf, int i) {
    buf[0]='l'; buf[1]='i'; buf[2]='b';
    int n = 3;
    if (i >= 10) { buf[n++] = (char)('0' + i / 10); buf[n++] = (char)('0' + i % 10); }
    else buf[n++] = (char)('0' + i);
    buf[n++]='.'; buf[n++]='s'; buf[n++]='o'; buf[n]=0;
}
int main(void){
    linux_ld_reset();
    int count = 0;
    char name[32];
    for (int i = 0; i < LINUX_LD_MAX_DEPS + 1; i++) {
        make_name(name, i);
        int idx = linux_ld_add_dep(name, 0x100000 * (i+1), 0x10000);
        if (idx >= 0) count++;
        else assert(idx == -28);
    }
    assert(count == LINUX_LD_MAX_DEPS);
    return 0;
}
''', [], stub_gfx=True)

    def test_find_so_default_paths(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    char path[LINUX_LD_MAX_PATH];
    int rc = linux_ld_find_so("libc.so.6", path, sizeof(path));
    assert(rc == 0);
    assert(strstr(path, "libc.so.6") != 0);
    assert(strstr(path, "/lib/") != 0 || strstr(path, "/usr/lib/") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_find_so_custom_path(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_path("/opt/chrome/libs/");
    char path[LINUX_LD_MAX_PATH];
    int rc = linux_ld_find_so("libchrome.so", path, sizeof(path));
    assert(rc == 0);
    assert(strstr(path, "/opt/chrome/libs/libchrome.so") != 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_find_so_second_path_hit(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
#define CUSTOM_BLOB_EXISTS
''' + LD_STUBS + r'''
int linux_blob_exists(const char* path) {
    if (strstr(path, "nonexistent")) return 0;
    return 1;
}
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_path("/nonexistent/path/");
    linux_ld_add_search_path("/opt/chrome/libs/");
    char path[LINUX_LD_MAX_PATH];
    int rc = linux_ld_find_so("libchrome.so", path, sizeof(path));
    assert(rc == 0);
    assert(strstr(path, "/opt/chrome/libs/libchrome.so") != 0);
    assert(strstr(path, "nonexistent") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_find_so_all_miss_returns_enoent(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
#define CUSTOM_BLOB_EXISTS
''' + LD_STUBS + r'''
int linux_blob_exists(const char* path) { (void)path; return 0; }
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_search_path("/opt/chrome/libs/");
    char path[LINUX_LD_MAX_PATH];
    int rc = linux_ld_find_so("libmissing.so", path, sizeof(path));
    assert(rc == -2);
    return 0;
}
''', [], stub_gfx=True)

    def test_tls_image_aggregation(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    linux_ld_reset();
    linux_ld_add_dep("libc.so.6", 0x400000, 0x100000);
    linux_ld_get_ctx()->deps[0].tls_size = 256;
    linux_ld_add_dep("libpthread.so.0", 0x500000, 0x80000);
    linux_ld_get_ctx()->deps[1].tls_size = 512;
    uint64_t base, size;
    int rc = linux_ld_load_tls_image(&base, &size);
    assert(rc == 0);
    assert(size == 768);
    return 0;
}
''', [], stub_gfx=True)

    def test_plt_resolve(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux_ld.h"
''' + LD_STUBS + r'''
#include "linux_ld.c"
int main(void){
    uint64_t got = 0;
    int rc = linux_ld_resolve_plt(&got, 0x1234);
    assert(rc == 0);
    got = 0x1234;
    rc = linux_ld_resolve_plt(&got, 0x1234);
    assert(rc == -11);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()

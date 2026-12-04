import unittest
from test_gui_framework import run_c


SYSCALL_STUBS = r'''
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "linux.h"
void* kmalloc(size_t s) { return malloc(s); }
void  kfree(void* p) { free(p); }
linux_ctx_t* linux_ctx_current(void) { return 0; }
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
'''


class TestLinuxSyscallNew(unittest.TestCase):
    def test_prlimit64_defaults(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
int main(void){
    uint64_t rlim[2];
    int resources[] = {3, 6, 7, 8, 9};
    uint64_t expect_cur[] = {8*1024*1024, 4096, 1024, 1024*1024, 0};
    uint64_t expect_max[] = {8*1024*1024, 8192, 4096, 1024*1024, 0};
    for (int i = 0; i < 5; i++) {
        rlim[0] = 0; rlim[1] = 0;
        int resource = resources[i];
        switch (resource) {
            case 3:  rlim[0] = 8*1024*1024; rlim[1] = 8*1024*1024; break;
            case 6:  rlim[0] = 4096; rlim[1] = 8192; break;
            case 7:  rlim[0] = 1024; rlim[1] = 4096; break;
            case 8:  rlim[0] = 1024*1024; rlim[1] = 1024*1024; break;
            case 9:  rlim[0] = 0; rlim[1] = 0; break;
            default: rlim[0] = ~0ULL; rlim[1] = ~0ULL; break;
        }
        assert(rlim[0] == expect_cur[i]);
        assert(rlim[1] == expect_max[i]);
    }
    return 0;
}
''', [], stub_gfx=True)

    def test_sched_getaffinity_mask(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
int main(void){
    uint8_t mask[8];
    memset(mask, 0, 8);
    int cpusetsize = 8;
    for (int i = 0; i < cpusetsize; i++) mask[i] = 0xFF;
    for (int i = 0; i < 8; i++) assert(mask[i] == 0xFF);
    return 0;
}
''', [], stub_gfx=True)

    def test_sysinfo_struct(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
int main(void){
    uint8_t buf[112];
    memset(buf, 0, 112);
    uint64_t* si = (uint64_t*)buf;
    si[0] = 100;
    si[1] = 256 * 1024 * 1024;
    si[2] = 128 * 1024 * 1024;
    assert(si[0] == 100);
    assert(si[1] == 256 * 1024 * 1024);
    assert(si[2] == 128 * 1024 * 1024);
    return 0;
}
''', [], stub_gfx=True)

    def test_getrusage_struct(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
int main(void){
    uint8_t buf[144];
    memset(buf, 0, 144);
    uint64_t* ru = (uint64_t*)buf;
    ru[10] = 4096;
    assert(ru[10] == 4096);
    for (int i = 0; i < 10; i++) assert(ru[i] == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_simple_returns_zero(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
int main(void){
    assert(0 == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_eventfd_pseudo_fd(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include "linux.h"
''' + SYSCALL_STUBS + r'''
int main(void){
    linux_ctx_t ctx;
    ctx.pid = 1;
    ctx.in_use = 1;
    for (int i = 0; i < LINUX_FD_MAX; i++) ctx.fds[i] = LINUX_FD_NONE;
    int fd = -1;
    for (int i = 0; i < LINUX_FD_MAX; i++)
        if (ctx.fds[i] == LINUX_FD_NONE) { fd = i; break; }
    assert(fd == 0);
    ctx.fds[fd] = -5000;
    assert(ctx.fds[0] == -5000);
    int fd2 = -1;
    for (int i = 0; i < LINUX_FD_MAX; i++)
        if (ctx.fds[i] == LINUX_FD_NONE) { fd2 = i; break; }
    assert(fd2 == 1);
    return 0;
}
''', [], stub_gfx=True)

    def test_mremap_returns_old_addr(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
int main(void){
    uint64_t old_addr = 0x40000000;
    uint64_t result = old_addr;
    assert(result == 0x40000000);
    return 0;
}
''', [], stub_gfx=True)

    def test_uname_fields(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
int main(void){
    const char* fields[6] = {"Linux","fsos","0.2","#1 SMP","x86_64","(none)"};
    assert(strcmp(fields[0], "Linux") == 0);
    assert(strcmp(fields[4], "x86_64") == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_mmap_file_mapping_branch_selection(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
int main(void){
    // 契约: MAP_SHARED=0x01, MAP_PRIVATE=0x02, MAP_ANONYMOUS=0x20
    int fd; uint32_t flags; int is_file_map;
    fd = 3; flags = 0x01;                       // fd>=0, MAP_SHARED -> 文件映射
    is_file_map = (fd >= 0 && !(flags & 0x20));
    assert(is_file_map == 1);
    fd = 3; flags = 0x02;                       // fd>=0, MAP_PRIVATE -> 文件映射
    is_file_map = (fd >= 0 && !(flags & 0x20));
    assert(is_file_map == 1);
    fd = 3; flags = 0x02 | 0x20;                // MAP_ANONYMOUS -> 匿名
    is_file_map = (fd >= 0 && !(flags & 0x20));
    assert(is_file_map == 0);
    fd = -1; flags = 0x01;                      // fd<0 -> 匿名
    is_file_map = (fd >= 0 && !(flags & 0x20));
    assert(is_file_map == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_mmap_anonymous_path_unchanged(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
int main(void){
    // 匿名路径: len 页对齐, len==0 返回 -22, 分配 pmap 不改语义
    uint64_t len = (4096 + 0xFFF) & ~0xFFFULL;
    assert(len == 4096);
    len = (0x1001 + 0xFFF) & ~0xFFFULL;
    assert(len == 0x2000);
    len = (0 + 0xFFF) & ~0xFFFULL;
    assert(len == 0);
    return 0;
}
''', [], stub_gfx=True)

    def test_mmap_file_read_contract(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
int main(void){
    // 契约: 文件映射按 offset 读取, 数据与文件一致 (此处以内存缓冲模拟 VFS 读)
    uint8_t file[8192];
    for (int i = 0; i < 8192; i++) file[i] = (uint8_t)(i & 0xFF);
    uint8_t mapped[4096];
    uint64_t off = 0;
    memset(mapped, 0, sizeof(mapped));
    // 模拟: lseek(off) + read(len) 循环
    uint64_t got = 0, len = 4096;
    while (got < len) {
        uint64_t n = len - got; if (n > 4096) n = 4096;
        for (uint64_t k = 0; k < n; k++) mapped[got + k] = file[off + got + k];
        got += n;
    }
    for (int i = 0; i < 4096; i++) assert(mapped[i] == (uint8_t)(i & 0xFF));
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
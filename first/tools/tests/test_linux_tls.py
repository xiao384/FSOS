"""x86-64 TLS 初始化测试: PT_TLS 解析、布局跨度、TCB 自引用、镜像拷贝。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>

#define LINUX_LD_HOST
#define FSOS_SERIAL_HOST 1
static uint8_t g_mem[1 << 20];
static uint64_t g_base = 0x10000000ULL;
void ld_hook_mem_read(uint64_t v, void* b, int n) {
    memcpy(b, g_mem + (v - g_base), n);
}
void ld_hook_mem_write(uint64_t v, const void* b, int n) {
    memcpy(g_mem + (v - g_base), b, n);
}
void syslog(int level, const char* fmt, ...) { (void)level; (void)fmt; }
#include "linux_blob.h"   /* 为下面的 blob 桩提供 linux_blob_t 类型 */
#include "linux_elf_loader.h"  /* linux_elf_info_t */
int linux_blob_open(const char* p, linux_blob_t* b) { (void)p; (void)b; return -2; }
void linux_blob_close(linux_blob_t* b) { (void)b; }
uint64_t linux_blob_size(const linux_blob_t* b) { (void)b; return 0; }
int linux_blob_read(const linux_blob_t* b, uint64_t o, void* buf, int n) { (void)b;(void)o;(void)buf; return n; }
int linux_blob_exists(const char* p) { (void)p; return 0; }
int linux_elf_parse(linux_blob_t* b, linux_elf_info_t* info) { (void)b;(void)info; return -8; }
#include "linux_ld.c"

int main(void) {
    linux_ld_reset_objects();
    assert(linux_ld_tls_span() == 0);   // 无 TLS 模块时不分配区域

    /* 添加两个有 TLS 的依赖: 256B/align16 与 512B/align32 */
    linux_ld_dep_t* a = &g_ld_ctx.deps[0];
    memset(a, 0, sizeof(*a));
    a->in_use = 1; a->loaded = 1; a->base = g_base;
    a->tls_size = 128; a->tls_memsz = 256; a->tls_align = 16; a->tls_vaddr = 0x1000;
    /* 源 TLS 镜像: 在 base+0x1000 写 0xAB 128 字节 */
    memset(g_mem + 0x1000, 0xAB, 128);
    linux_ld_dep_t* b = &g_ld_ctx.deps[1];
    memset(b, 0, sizeof(*b));
    b->in_use = 1; b->loaded = 1; b->base = g_base;
    b->tls_size = 64; b->tls_memsz = 512; b->tls_align = 32; b->tls_vaddr = 0x3000;
    memset(g_mem + 0x3000, 0xCD, 64);
    g_ld_ctx.count = 2;

    /* span: a@0 (256) -> b 对齐32->256 (512) -> TCB16 = 784 */
    uint64_t span = linux_ld_tls_span();
    assert(span == 784);

    uint64_t tls_area = g_base + 0x8000;
    uint64_t fs = linux_ld_init_tls(tls_area);
    /* glibc x86-64: TCB 在 TLS 区末尾, fs 指向 TCB (变量用负偏移) */
    assert(fs == tls_area + span - 16);

    /* TCB fs:0 = 自身 */
    uint64_t self;
    memcpy(&self, g_mem + (fs - g_base), 8);
    assert(self == fs);

    /* a 的 TLS 块在 tls_area+0, 拷贝 128 字节 0xAB, bss 尾部清零 */
    for (int i = 0; i < 128; i++) assert(g_mem[0x8000 + i] == 0xAB);
    for (int i = 128; i < 256; i++) assert(g_mem[0x8000 + i] == 0);
    assert(a->tls_base == tls_area);

    /* b 的 TLS 块: 256 (已 32 对齐); 拷贝 64 字节 0xCD */
    assert(b->tls_base == tls_area + 256);
    for (int i = 0; i < 64; i++) assert(g_mem[tls_area - g_base + 256 + i] == 0xCD);
    for (int i = 64; i < 512; i++) assert(g_mem[tls_area - g_base + 256 + i] == 0);
    return 0;
}
'''


class LinuxTLSTests(unittest.TestCase):
    def test_tls_layout_and_copy(self):
        run_c(HARNESS, [])   # HARNESS 已 #include linux_ld.c, 不再重复编译

    def test_fields_in_headers(self):
        from pathlib import Path
        root = Path(__file__).resolve().parents[2]
        elf_h = (root / "kernel/core/linux_elf_loader.h").read_text(encoding="utf-8")
        self.assertIn("uint64_t tls_align", elf_h)
        self.assertIn("uint64_t tls_vaddr", elf_h)
        ld_h = (root / "kernel/core/linux_ld.h").read_text(encoding="utf-8")
        self.assertIn("uint64_t linux_ld_tls_span(void)", ld_h)
        self.assertIn("uint64_t linux_ld_init_tls(uint64_t tls_area)", ld_h)


if __name__ == "__main__":
    unittest.main()

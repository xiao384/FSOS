// libc.c - FSOS 用户态最小 C 库实现 (Phase 1)
//
// 说明:
//  * 用户 ELF 以"扁平镜像 + PT_LOAD"方式加载, elf_load 会按 p_memsz > p_filesz
//    把 .bss 清零, 因此可以使用零初始化全局变量。
//  * 全部地址运算使用 intptr_t/uintptr_t (LLP64 下 long 仅 32 位)。
#include "libc.h"
#include <stdarg.h>

// MinGW gcc 会在 main 开头插入对 __main 的调用 (构造函数运行时钩子);
// 我们无 C++ 全局构造, 提供一个空实现满足链接。
void __main(void) { }

// 堆指针: 初值 1 作"未初始化"哨兵 (也可放 .bss, 此处保守用 .data)
static char* g_heap = (char*)1;

uint64_t strlen(const char* s) {
    uint64_t n = 0;
    while (s && s[n]) n++;
    return n;
}
void* memcpy(void* d, const void* s, uint64_t n) {
    char* p = (char*)d; const char* q = (const char*)s;
    for (uint64_t i = 0; i < n; i++) p[i] = q[i];
    return d;
}
void* memset(void* d, int c, uint64_t n) {
    char* p = (char*)d;
    for (uint64_t i = 0; i < n; i++) p[i] = (char)c;
    return d;
}
int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

// ---- 堆: bump 分配器, 通过 SYS_BRK 向内核申请页面 ----
void* malloc(uint64_t n) {
    if ((uintptr_t)g_heap <= 1) {
        int64_t b = fsos_brk(0);              // 查询堆基址 (内核首次返回 USER_HEAP_BASE)
        if (b <= 0) return 0;
        g_heap = (char*)(intptr_t)b;
    }
    n = (n + 15U) & ~(uint64_t)15U;           // 16 字节对齐
    char* p = g_heap;
    intptr_t np = (intptr_t)p + (intptr_t)n;
    int64_t got = fsos_brk((int64_t)np);      // 提交: 内核按需映射 [old,new)
    if (got < 0 || (intptr_t)got < np) return 0;
    g_heap = (char*)np;
    return p;
}
void free(void* p) { (void)p; }               // bump 分配器: Phase 1 暂不回收

int puts(const char* s) {
    uint64_t n = strlen(s);
    fsos_write(s, n);
    fsos_write("\n", 1);
    return (int)n;
}
void exit(int code) { fsos_exit(code); for (;;) { } }

// ---- 极简 printf: %d %u %x %c %s %% ----
static int fmt_int(char* out, int p, int64_t v, int base) {
    char t[24]; int n = 0;
    uint64_t u;
    if (base == 10 && v < 0) { out[p++] = '-'; u = (uint64_t)(-v); }
    else u = (uint64_t)v;
    if (u == 0) t[n++] = '0';
    while (u) {
        int d = (int)(u % (uint64_t)base);
        t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        u /= (uint64_t)base;
    }
    while (n > 0) out[p++] = t[--n];
    return p;
}
int printf(const char* fmt, ...) {
    char buf[256]; int p = 0;
    va_list ap; va_start(ap, fmt);
    for (const char* s = fmt; *s && p < 240; s++) {
        if (*s != '%') { buf[p++] = *s; continue; }
        s++;
        if      (*s == 'd') p = fmt_int(buf, p, (int64_t)va_arg(ap, int), 10);
        else if (*s == 'u') p = fmt_int(buf, p, (int64_t)va_arg(ap, unsigned), 10);
        else if (*s == 'x') p = fmt_int(buf, p, (int64_t)va_arg(ap, unsigned), 16);
        else if (*s == 'c') buf[p++] = (char)va_arg(ap, int);
        else if (*s == 's') {
            const char* q = va_arg(ap, const char*);
            if (!q) q = "(null)";
            while (*q && p < 240) buf[p++] = *q++;
        }
        else if (*s == '%') buf[p++] = '%';
        else if (*s) { buf[p++] = '%'; buf[p++] = *s; }
    }
    va_end(ap);
    fsos_write(buf, (uint64_t)p);
    return p;
}

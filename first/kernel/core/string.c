// string.c - 内核自有 C 运行时字符串/内存函数 (freestanding, 不依赖 MicroPython libc)
//
// 某些构建路径 (如 --no-python 桩构建) 不会链接 MicroPython 的 libc, 而部分既有
// 模块 (sandbox_policy.c / surface_cache.c) 调用 memset/memcpy。这里提供一份独立
// 实现, 使内核在所有构建配置下都能链接, 且不依赖可选的运行时代码。
//
// 符号归属 (唯一实现, 详见 kstring.c 顶部说明):
//   memset / memcpy / memmove / memcmp / strlen / strcmp -> 本文件
//   strncmp / strcpy / strncpy                           -> kstring.c
// cxx_runtime.cpp 以 weak 符号提供 memset/memcpy/memmove, 本文件的强定义会胜出。
#include <stddef.h>

void* memset(void* s, int c, size_t n){
    unsigned char* p = (unsigned char*)s;
    while(n--) *p++ = (unsigned char)c;
    return s;
}
void* memcpy(void* d, const void* s, size_t n){
    unsigned char* p = (unsigned char*)d;
    const unsigned char* q = (const unsigned char*)s;
    while(n--) *p++ = *q++;
    return d;
}
// memmove: 允许源与目标重叠 (memcpy 不允许)。过去只有 cxx_runtime.cpp 的 weak 版本,
// --no-python 之外仍能链接, 但语义上必须有明确归属, 故在此提供强定义。
void* memmove(void* d, const void* s, size_t n){
    unsigned char* p = (unsigned char*)d;
    const unsigned char* q = (const unsigned char*)s;
    if(p == q) return d;
    if(p < q){ while(n--) *p++ = *q++; }
    else { p += n; q += n; while(n--) *--p = *--q; }
    return d;
}
int memcmp(const void* a, const void* b, size_t n){
    const unsigned char* p = (const unsigned char*)a;
    const unsigned char* q = (const unsigned char*)b;
    while(n--){ if(*p != *q) return (int)*p - (int)*q; p++; q++; }
    return 0;
}
size_t strlen(const char* s){
    size_t n = 0;
    while(s && s[n]) n++;
    return n;
}
// 容忍 NULL 实参 (返回 1/0 表示不等/相等)。这是本项目内两个历史实现中较安全的一个,
// 现已合并为唯一实现 —— 另一个版本对 NULL 直接解引用。
int strcmp(const char* a, const char* b){
    if(!a||!b) return (a==b)?0:1;
    while(*a && *a == *b){ a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

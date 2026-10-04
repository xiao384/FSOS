// kstring.c - 内核最小 C 字符串/内存函数
//
// 背景: 内核以 -ffreestanding 编译, 不链接系统 libc。多数字符串操作被 GCC
// 内联为 __builtin_*, 但当调用点无法内联时 (例如 -Os 下的长循环或跨函数
// 常量传播失效), 编译器仍会生成对 strcmp/strcpy/strlen 的外部引用, 导致
// 链接期 "undefined reference"。此前内核代码量小、全部被内联所以没暴露;
// 接入语言运行时框架 (lang.c) 与 C 解释器 (cint.c) 后开始报未定义符号。
//
// 因此这里提供一份最小实现。符号归属必须唯一, 否则 -Wl,--allow-multiple-definition
// 会让链接器静默挑一个实现 (挑中哪个取决于链接顺序, 而非作者意图):
//   strlen / strcmp / memcmp / memcpy / memset  -> string.c (唯一实现)
//   strncmp / strcpy / strncpy                  -> 本文件
// 历史问题: 本文件与 string.c 曾各自定义 strlen/strcmp/memcmp, 且两者的 strcmp
// 对 NULL 实参的行为不一致 (string.c 容忍并返回 1, 本文件直接解引用 -> 崩溃),
// 已统一合并到 string.c 的容忍版本。
#include <stddef.h>

int strncmp(const char* a, const char* b, size_t n) {
    while (n--) {
        if (*a != *b) return (int)(unsigned char)*a - (int)(unsigned char)*b;
        if (!*a) break;
        a++; b++;
    }
    return 0;
}

char* strcpy(char* dst, const char* src) {
    char* d = dst;
    while ((*d++ = *src++)) ;
    return dst;
}

char* strncpy(char* dst, const char* src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

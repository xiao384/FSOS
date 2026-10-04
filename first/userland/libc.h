// libc.h - FSOS 用户态最小 C 库 (Phase 1)
//
// 只依赖 fsos_syscall.h 的 syscall 封装, 不链接任何内核符号, 使应用与内核解耦。
// 注意: 全部整型使用 int64_t / uint64_t (LLP64 下 long 为 32 位, 不能承载指针)。
#ifndef FSOS_LIBC_H
#define FSOS_LIBC_H

#include "fsos_syscall.h"

// 字符串 / 内存
uint64_t strlen(const char* s);
void*    memcpy(void* d, const void* s, uint64_t n);
void*    memset(void* d, int c, uint64_t n);
int      strcmp(const char* a, const char* b);

// 堆 (基于 SYS_BRK 的 bump 分配器)
void* malloc(uint64_t n);
void  free(void* p);

// 输出 / 进程
int   puts(const char* s);
int   printf(const char* fmt, ...);
void  exit(int code) __attribute__((noreturn));

#endif // FSOS_LIBC_H

/* Machine words plus the MS x64 nonvolatile SIMD register bank. */
#ifndef SETJMP_H
#define SETJMP_H
#include <stdint.h>
typedef uintptr_t jmp_buf[32];
int setjmp(jmp_buf env) __attribute__((returns_twice));
void longjmp(jmp_buf env, int val) __attribute__((noreturn));
#endif

/* FSOS kernel heap API, independent of the host C runtime. */
#ifndef FSOS_LIBC_STDLIB_H
#define FSOS_LIBC_STDLIB_H
#include <stddef.h>
void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *pointer, size_t size);
void free(void *pointer);
void abort(void) __attribute__((noreturn));
int abs(int value);
long labs(long value);
#endif

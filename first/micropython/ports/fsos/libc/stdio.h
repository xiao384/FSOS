/* Freestanding declarations; implementations live in shared/libc/printf.c. */
#ifndef FSOS_LIBC_STDIO_H
#define FSOS_LIBC_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
int printf(const char *format, ...);
int vprintf(const char *format, va_list args);
int snprintf(char *buffer, size_t size, const char *format, ...);
int vsnprintf(char *buffer, size_t size, const char *format, va_list args);
int sprintf(char *buffer, const char *format, ...);
int puts(const char *text);
int putchar(int character);
#endif

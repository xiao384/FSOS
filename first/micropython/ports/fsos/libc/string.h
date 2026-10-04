/* Implemented by MicroPython shared/libc/string0.c and the FSOS kernel. */
#ifndef FSOS_LIBC_STRING_H
#define FSOS_LIBC_STRING_H
#include <stddef.h>
void *memcpy(void *dest, const void *source, size_t size);
void *memmove(void *dest, const void *source, size_t size);
void *memset(void *dest, int value, size_t size);
int memcmp(const void *a, const void *b, size_t size);
void *memchr(const void *text, int value, size_t size);
size_t strlen(const char *text);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t size);
char *strcpy(char *dest, const char *source);
char *strncpy(char *dest, const char *source, size_t size);
char *stpcpy(char *dest, const char *source);
char *strcat(char *dest, const char *source);
char *strchr(const char *text, int value);
char *strstr(const char *text, const char *needle);
size_t strspn(const char *text, const char *accept);
size_t strcspn(const char *text, const char *reject);
#endif

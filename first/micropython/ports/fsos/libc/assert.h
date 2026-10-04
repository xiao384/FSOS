#ifndef FSOS_LIBC_ASSERT_H
#define FSOS_LIBC_ASSERT_H
#ifdef NDEBUG
#define assert(expression) ((void)0)
#else
void abort(void) __attribute__((noreturn));
#define assert(expression) ((expression) ? (void)0 : abort())
#endif
#endif

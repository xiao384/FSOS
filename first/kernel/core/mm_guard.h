// mm_guard.h - K1-T3 内核栈守卫页
#ifndef MM_GUARD_H
#define MM_GUARD_H

#include <stdint.h>

#define MM_GUARD_MAX 16

// stack_base 必须是 4KB 对齐的栈下沿；守卫页为 [stack_base-4096, stack_base)。
int  mm_guard_install(uint64_t stack_base, uint32_t stack_size, uint64_t* guard_va);
void mm_guard_release(uint64_t guard_va);
int  mm_guard_hit(uint64_t addr);
int  mm_guard_count(void);

#endif // MM_GUARD_H
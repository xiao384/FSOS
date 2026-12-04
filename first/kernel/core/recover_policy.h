// recover_policy.h - K4-T3 ring0 panic 软恢复判定
#ifndef RECOVER_POLICY_H
#define RECOVER_POLICY_H

#include <stdint.h>

#define RECOVER_MAX_STRIKES 3

typedef enum {
    RECOVER_KILL_TASK = 0,
    RECOVER_PANIC = 1
} recover_class_t;

recover_class_t recover_classify(uint32_t vector, uint64_t cr2, uint64_t stack_top);
void     recover_note(uint32_t vector);
uint32_t recover_count(uint32_t vector);

#endif // RECOVER_POLICY_H
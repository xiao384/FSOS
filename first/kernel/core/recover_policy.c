// recover_policy.c - K4-T3 保守软恢复判定。
//
// 仅同任务 #PF 且 CR2 落在用户地址区才允许“终止任务继续”;
// #DF/栈损坏/无法判定一律 RECOVER_PANIC。同类累计 3 次由调用方升级 panic。
#include "recover_policy.h"
#include "paging.h"

static uint32_t g_count[32];

recover_class_t recover_classify(uint32_t vector, uint64_t cr2, uint64_t stack_top) {
    if (vector != 14) return RECOVER_PANIC;          /* 仅 #PF 可判定 */
    if (stack_top < 0x100000ULL || stack_top >= 0x40000000ULL)
        return RECOVER_PANIC;                        /* 栈指针明显损坏 */
    if (cr2 >= USER_SPACE_START && cr2 < USER_SPACE_END)
        return RECOVER_KILL_TASK;
    return RECOVER_PANIC;
}

void recover_note(uint32_t vector) {
    if (vector < 32) g_count[vector]++;
}

uint32_t recover_count(uint32_t vector) {
    return vector < 32 ? g_count[vector] : 0xFFFFFFFFu;
}
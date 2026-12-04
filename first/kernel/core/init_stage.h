#ifndef INIT_STAGE_H
#define INIT_STAGE_H

/* kernel_completion K0-T9: 初始化阶段诊断。
 * 固定 8 段（7 个核心名 + config-syslog），门禁只强断言 7 个核心名。
 * 只加标记，不移动任何 init 调用的相对顺序。 */

typedef enum {
    INIT_STAGE_HEAP = 0,
    INIT_STAGE_GDT_SYSCALL,
    INIT_STAGE_PAGING,
    INIT_STAGE_PMM,
    INIT_STAGE_DRIVERS,
    INIT_STAGE_SCHED,
    INIT_STAGE_VFS,
    INIT_STAGE_CONFIG_SYSLOG,
    INIT_STAGE_COUNT
} init_stage_t;

void init_stage_begin(init_stage_t stage);
void init_stage_end(init_stage_t stage);
/* required=1: 输出 fail 后停机（生产）；Host 测试置标志并返回 -1。
 * required=0: 输出 fail + 一次 [degrade]，返回 0。 */
int  init_stage_fail(init_stage_t stage, int code, int required);

const char* init_stage_name(init_stage_t stage);
int init_stage_is_core(init_stage_t stage);
#ifdef INIT_STAGE_HOST_TEST
int init_stage_host_panic_count(void);
int init_stage_host_degrade_count(void);
#endif

#endif
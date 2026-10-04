// sandbox.h - 软件沙盒安全机制 统一对外接口
// 设计依据: .codeartsdoer/specs/sandbox_security/design.md
// 设计哲学: 对外极致安全(统一沙盒测试) + 对内绝对自由(管理员可绕过)
#ifndef SANDBOX_H
#define SANDBOX_H

#include <stdint.h>

// 沙盒编译开关 (可由构建系统覆盖)
#ifndef FSOS_SANDBOX_ENABLED
#define FSOS_SANDBOX_ENABLED 1
#endif

// ============================================================
// 编译时常量
// ============================================================
#define SANDBOX_TEST_TIMEOUT_SEC    60
#define SANDBOX_AUDIT_RING_SIZE     256
#define SANDBOX_MAX_EVENTS          1024
#define SANDBOX_TRUST_MAX           128
// freestanding 无可靠墙钟, 用指令计数代理超时
#define SANDBOX_INSTRUCTION_LIMIT   10000000

// ============================================================
// 持久化路径约定
// ============================================================
#define SANDBOX_TRUST_FILE    "/var/sandbox_trust.list"
#define SANDBOX_POLICY_FILE   "/var/sandbox_policy.cfg"
#define SANDBOX_AUDIT_FILE    "/var/sandbox_audit.log"
#define SANDBOX_RULES_FILE    "/var/sandbox_rules.rules"

// ============================================================
// 软件包标识
// ============================================================
typedef struct {
    char id[64];
    char source[32];
    char checksum[65];
    char path[256];
} sandbox_package_t;

// ============================================================
// 准入决策类型
// ============================================================
typedef enum {
    SANDBOX_ADMIT_ALLOW = 0,
    SANDBOX_ADMIT_DENY,
    SANDBOX_ADMIT_CONFIRM,
} sandbox_admit_result_t;

typedef enum {
    SANDBOX_REASON_TEST_PASS = 0,
    SANDBOX_REASON_TEST_HARMFUL,
    SANDBOX_REASON_TEST_SUSPICIOUS,
    SANDBOX_REASON_TRUSTED,
    SANDBOX_REASON_BYPASS,
    SANDBOX_REASON_DEGRADED,
} sandbox_admit_reason_t;

typedef struct {
    sandbox_admit_result_t result;
    sandbox_admit_reason_t reason;
    uint32_t timestamp;
    char test_verdict[16];
    char risk_level[16];
    uint32_t test_duration_sec;
} sandbox_admit_decision_t;

// ============================================================
// 行为事件类型
// ============================================================
typedef enum {
    SANDBOX_EVENT_FILE_ACCESS = 0,
    SANDBOX_EVENT_NETWORK,
    SANDBOX_EVENT_PROCESS_CREATE,
    SANDBOX_EVENT_SYSCALL,
    SANDBOX_EVENT_RESOURCE_EXCEED,
    SANDBOX_EVENT_BOUNDARY_VIOLATION,
} sandbox_event_type_t;

typedef struct {
    sandbox_event_type_t type;
    uint32_t timestamp;
    char detail[128];
    uint32_t resource_value;
} sandbox_event_t;

// ============================================================
// 测试结论
// ============================================================
typedef enum {
    SANDBOX_VERDICT_HARMLESS = 0,
    SANDBOX_VERDICT_SUSPICIOUS,
    SANDBOX_VERDICT_HARMFUL,
    SANDBOX_VERDICT_TIMEOUT,
    SANDBOX_VERDICT_FAILED,
    SANDBOX_VERDICT_INCOMPLETE,
} sandbox_verdict_t;

// 测试报告 (events 为指针, 由 runner 的静态缓冲区支撑, 避免 139KB 栈溢出)
// 诚实性说明: FSOS 暂无隔离执行环境, 因此 runner 只能做静态检查 ——
//   verdict 恒为 SANDBOX_VERDICT_INCOMPLETE (绝不默认 HARMLESS),
//   complete 恒为 0 (表示"未做完整运行时测试"), events 为静态发现。
typedef struct {
    sandbox_verdict_t verdict;   // 测试结论 (静态检查下恒为 INCOMPLETE)
    char risk_level[16];
    const sandbox_event_t* events;
    int event_count;
    uint32_t duration_sec;       // 未执行被测代码时为 0
    uint32_t timestamp;
    int complete;                // 1=完整运行时测试; 0=不完整/未做运行时测试
} sandbox_test_report_t;

// ============================================================
// 沙盒策略 (资源限制 + 白黑名单)
// ============================================================
typedef struct {
    uint32_t cpu_limit_percent;
    uint32_t memory_limit_mb;
    uint32_t disk_write_limit_mb;
    uint32_t network_limit_kbps;
    char whitelist[16][64];
    int whitelist_count;
    char blacklist[16][64];
    int blacklist_count;
} sandbox_policy_t;

// ============================================================
// 公共工具函数
// ============================================================
int sandbox_str_append(char* dst, int dst_size, const char* src);
void sandbox_str_copy(char* dst, int dst_size, const char* src);
int sandbox_str_prefix(const char* str, const char* prefix);
void sandbox_itoa(uint32_t val, char* out);

#endif // SANDBOX_H
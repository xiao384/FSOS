// sandbox_runner.c - 沙盒测试执行实现
//
// 诚实性说明 (重要, 勿改回):
//   FSOS 目前**没有**能运行不受信任原生软件包的隔离执行环境。vm.c 只是一个
//   17 条操作码的栈式字节码玩具, 无法解释 x86-64 原生代码, 更没有 syscall/FS
//   拦截能力。旧实现把 pkg->path (一个路径字符串) 当字节码喂给 VM, 并预置
//   verdict=HARMLESS —— 那既不是运行时测试, 结论方向也是错的 (静默放行)。
//
//   现在本模块只做"字节里能确证的事":
//     1) 读取包文件的真实字节 (VFS), 只做静态特征扫描;
//     2) 把静态发现组装成行为事件流, 由 sandbox_judge 判定风险等级;
//     3) 结论恒为 SANDBOX_VERDICT_INCOMPLETE + complete=0, 明示"未做运行时测试",
//        由决策层 (sandbox_admit) 路由为"需要用户显式确认"。
//
//   前置条件: 无。内核尚未 vfs_init() 时会自动跳过文件读取 (结论仍为 incomplete),
//   绝不会在 VFS 未初始化时调用 vfs_* 导致崩溃。
#include "sandbox_runner.h"
#include "vfs.h"
#include "config.h"    // 仅用于判断 VFS 是否已就绪 (见 sandbox_vfs_ready)
#include <string.h>

static sandbox_event_t g_events[SANDBOX_MAX_EVENTS];
static int g_event_count = 0;
static int g_event_overflow = 0;
static uint32_t g_runner_tick = 0;

// 静态扫描缓冲区: 只读包文件开头 4KB (足以命中特征串, 不为一次静态检查堆大缓冲)
#define SANDBOX_STATIC_BYTES 4096
static char g_static_buf[SANDBOX_STATIC_BYTES];

// 静态危险特征串: 命中即产出一条对应类型的行为事件 (detail = 命中串本身,
// 因此策略白/黑名单可以直接用这些串做前缀匹配)。
typedef struct {
    const char* token;
    sandbox_event_type_t type;
} sandbox_static_sig_t;

static const sandbox_static_sig_t g_static_sigs[] = {
    { "http://",      SANDBOX_EVENT_NETWORK },
    { "https://",     SANDBOX_EVENT_NETWORK },
    { "socket",       SANDBOX_EVENT_NETWORK },
    { "exec",         SANDBOX_EVENT_PROCESS_CREATE },
    { "system(",      SANDBOX_EVENT_PROCESS_CREATE },
    { "/bin/sh",      SANDBOX_EVENT_PROCESS_CREATE },
    { "/etc/passwd",  SANDBOX_EVENT_FILE_ACCESS },
    { "/etc/shadow",  SANDBOX_EVENT_FILE_ACCESS },
    { "/dev/sd",      SANDBOX_EVENT_FILE_ACCESS },
    { "/boot",        SANDBOX_EVENT_FILE_ACCESS },
};

static void sandbox_event_callback(sandbox_event_type_t type,
                                    const char* detail,
                                    uint32_t resource_value) {
    if (g_event_count >= SANDBOX_MAX_EVENTS) {
        g_event_overflow = 1;
        return;
    }
    sandbox_event_t* ev = &g_events[g_event_count++];
    ev->type = type;
    ev->timestamp = ++g_runner_tick;
    ev->resource_value = resource_value;
    sandbox_str_copy(ev->detail, sizeof(ev->detail), detail ? detail : "");
}

// 定长缓冲内的子串查找 (不用 libc, 避免引入 strstr/memmem 依赖)
static int sandbox_static_find(const char* hay, int hay_len, const char* needle) {
    if (!hay || !needle || hay_len <= 0) return 0;
    int nlen = 0;
    while (needle[nlen]) nlen++;
    if (nlen <= 0 || nlen > hay_len) return 0;
    for (int i = 0; i + nlen <= hay_len; i++) {
        int j = 0;
        while (j < nlen && hay[i + j] == needle[j]) j++;
        if (j == nlen) return 1;
    }
    return 0;
}

// VFS 就绪判定: vfs_open() 会直接解引用根节点, 在 vfs_init() 之前调用会崩溃。
// kernel_main 的顺序是 vfs_init() -> config_init(), 且 config_init() 自身就要走 VFS,
// 因此"配置表非空"足以证明 VFS 已就绪。未就绪时宁可跳过读取 (结论 incomplete),
// 也绝不在未初始化时调用 vfs_* 造成内核崩溃。
static int sandbox_vfs_ready(void) {
    return config_count() > 0;
}

// 读包文件真实字节: 返回读到的字节数, <0 表示不存在/不可读
static int sandbox_load_package(const char* path) {
    if (!path || path[0] != '/') return -1;    // 只接受绝对路径 (VFS 语义)
    int ofd = vfs_open("/", path, VFS_O_RDONLY, 0);
    if (ofd < 0) return -1;
    int total = 0;
    while (total < SANDBOX_STATIC_BYTES) {
        int r = (int)vfs_read(ofd, g_static_buf + total,
                              (size_t)(SANDBOX_STATIC_BYTES - total));
        if (r <= 0) break;
        total += r;
    }
    vfs_close(ofd);
    return total;
}

int sandbox_test_run(const sandbox_package_t* pkg,
                     const sandbox_policy_t* policy,
                     sandbox_test_report_t* report_out) {
    if (!pkg || !policy || !report_out) return 0;

    g_event_count = 0;
    g_event_overflow = 0;

    memset(report_out, 0, sizeof(*report_out));
    report_out->events = g_events;
    report_out->event_count = 0;
    // 未执行任何被测代码 => 报告必然不完整, 结论未知
    report_out->complete = 0;
    report_out->verdict = SANDBOX_VERDICT_INCOMPLETE;
    sandbox_str_copy(report_out->risk_level, sizeof(report_out->risk_level), "unknown");

    if (pkg->id[0] == 0 && pkg->path[0] == 0) {
        sandbox_event_callback(SANDBOX_EVENT_SYSCALL,
                               "static:no package id/path", 0);
    } else {
        char detail[128];

        // 包标识/路径本身: 供策略黑名单前缀匹配
        if (pkg->id[0] != 0) {
            sandbox_str_copy(detail, sizeof(detail), pkg->id);
            sandbox_event_callback(SANDBOX_EVENT_FILE_ACCESS, detail, 0);
        }
        if (pkg->path[0] != 0) {
            sandbox_str_copy(detail, sizeof(detail), pkg->path);
            sandbox_event_callback(SANDBOX_EVENT_FILE_ACCESS, detail, 0);

            if (!sandbox_vfs_ready()) {
                sandbox_event_callback(SANDBOX_EVENT_SYSCALL,
                                       "static:vfs not ready, scan skipped", 0);
            } else {
                int n = sandbox_load_package(pkg->path);
                if (n <= 0) {
                    // 文件读不到就明确说"没查到", 绝不能当成"检查通过"
                    sandbox_event_callback(SANDBOX_EVENT_SYSCALL,
                                           "static:package unreadable", 0);
                } else {
                    int sig_count = (int)(sizeof(g_static_sigs) / sizeof(g_static_sigs[0]));
                    for (int i = 0; i < sig_count; i++) {
                        if (sandbox_static_find(g_static_buf, n, g_static_sigs[i].token)) {
                            sandbox_str_copy(detail, sizeof(detail), g_static_sigs[i].token);
                            sandbox_event_callback(g_static_sigs[i].type, detail, 0);
                        }
                    }
                }
            }
        }
    }

    report_out->event_count = g_event_count;
    // 没有执行任何被测代码, 不存在"测试耗时"; timestamp 只是逻辑序号
    report_out->duration_sec = 0;
    report_out->timestamp = g_runner_tick;

    if (g_event_overflow) {
        report_out->complete = 0;
        report_out->verdict = SANDBOX_VERDICT_INCOMPLETE;
    }

    sandbox_reset();
    return 1;
}

int sandbox_reset(void) {
    g_event_count = 0;
    g_event_overflow = 0;
    return 1;
}

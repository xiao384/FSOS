// port.h - 系统端口命名空间契约层 (port_namespace P0.2)
//
// 端口 = 内核受控通信端点标识。两类: 控制端口 1..100 / 网络端口 101..65535。
// 句柄复用 ctx->fds[], 编码 v = -(5000 + slot*1024 + gen), 与既有四段无交集。
// 本头只 include linux.h, linux.h 不 include 本头 (避免循环)。
#ifndef PORT_H
#define PORT_H

#include <stdint.h>
#include "linux.h"

// ==================== 句柄编码 ====================
#define LINUX_FD_IS_PORT(v)   ((v) < -LINUX_FD_PORT_BASE && (v) > -(LINUX_FD_PORT_BASE + PORT_HANDLE_SLOT_MAX * PORT_HANDLE_STRIDE))
#define PORT_HANDLE_SLOT(v)   (((-(int32_t)(v)) - LINUX_FD_PORT_BASE) / PORT_HANDLE_STRIDE)
#define PORT_HANDLE_GEN(v)    (((-(int32_t)(v)) - LINUX_FD_PORT_BASE) % PORT_HANDLE_STRIDE)
#define PORT_HANDLE_MAKE(slot, gen)  (-(LINUX_FD_PORT_BASE + (slot) * PORT_HANDLE_STRIDE + (gen)))

// ==================== 分类 ====================
typedef enum {
    PORT_CLASS_INVALID = -1,
    PORT_CLASS_RESERVED = 0,   // 0: 保留哨兵
    PORT_CLASS_CONTROL  = 1,   // 1..100
    PORT_CLASS_NETWORK  = 2    // 101..65535
} port_class_t;

// 控制面 5 态
typedef enum {
    PORT_CTRL_FREE = 0, PORT_CTRL_REGISTERED, PORT_CTRL_ACTIVE,
    PORT_CTRL_SUSPENDED, PORT_CTRL_RELEASED
} port_ctrl_state_t;

// 网络面 6 态（数值段 10..15, 与控制面 0..4 不重叠, 供 port_state_valid 跨类别判定）
typedef enum {
    PORT_NET_FREE = 10, PORT_NET_BOUND = 11, PORT_NET_LISTENING = 12,
    PORT_NET_CONNECTING = 13, PORT_NET_ESTABLISHED = 14, PORT_NET_CLOSED = 15
} port_net_state_t;

// ==================== 主体与常量 ====================
typedef enum {
    PORT_PRINCIPAL_KERNEL = 0, PORT_PRINCIPAL_SERVICE = 1, PORT_PRINCIPAL_PROCESS = 2
} port_principal_kind_t;

typedef struct {
    port_principal_kind_t kind;
    int sid;
    int pid;
    int session;
} port_principal_t;

#define SID_TERMINAL                    1
#define PORT_SESSION_RECOVERY_CONSOLE  (-100)
#define PORT_CONTROL_MAX                100
#define PORT_HANDLE_PER_PROC            8
#define PORT_NET_BIND_MAX               16
#define PORT_AUDIT_RING                 256
#define PORT_F_IMMUTABLE                0x1
#define PORT_F_AUDIT                    0x2
#define PORT_POLICY_ENABLED             1
#define PORT_BIND_TABLE_MAX             16
#define PORT_NET_LISTEN_BACKLOG_MAX     8

// ==================== 网络绑定 (P1.2) ====================
typedef enum {
    PORT_PROTO_NONE = 0, PORT_PROTO_TCP = 1, PORT_PROTO_UDP = 2
} port_proto_t;

typedef struct {
    int          in_use;
    port_proto_t proto;
    int          port_number;
    int          family;
    uint8_t      local_addr[4];
    uint8_t      wildcard;
    int          state;          // port_net_state_t
    int          pid;
    int          backlog;
    uint8_t      reuseaddr;
    uint8_t      privileged_grant;
    uint8_t      rx_ok;          // 恒 0（数据面由 S7.1 补齐）
} port_binding_t;

typedef struct {
    port_proto_t proto;
    int          port_number;
    int          family;
    uint8_t      local_addr[4];
    uint8_t      wildcard;
    uint8_t      state;
    uint8_t      privileged_grant;
    uint8_t      rx_ok;
    int          pid;
    int          backlog;
} port_bind_view_t;

// ==================== 事件 ====================
typedef enum {
    PORT_EV_CREATE = 0, PORT_EV_FREE, PORT_EV_BIND, PORT_EV_LISTEN,
    PORT_EV_CONNECT, PORT_EV_ACCEPT, PORT_EV_CLOSE, PORT_EV_DENY, PORT_EV_QUOTA
} port_event_t;

// ==================== 审计记录与统计 (P0.6) ====================
// 定长、零 payload（禁止把消息正文写进审计）
typedef struct {
    port_event_t ev;
    port_class_t cls;
    int          port_id;
    int          pid;
    int          result;        // 0 或负错误码
    uint32_t     correlation;
    uint32_t     timestamp_ms;
} port_audit_rec_t;

typedef struct {
    int ctrl_active;
    int ctrl_suspended;
    int ctrl_orphan;
    int ctrl_released;
    int handles_open;
    int bindings_open;
    int ctrl_drop;
    int priv_deny;
    int invalid_req;
    int leaks;
} port_stats_t;

// ==================== 注册描述与 ACL (P0.4) ====================
#define PORT_ACL_OWNER_ONLY  0
#define PORT_ACL_ALLOW_LIST  1
#define PORT_ACL_MAX         8

typedef struct {
    int mode;                  // OWNER_ONLY / ALLOW_LIST
    int allow_sid[PORT_ACL_MAX];
    int allow_pid[PORT_ACL_MAX];
    int allow_count;
} port_acl_t;

typedef struct {
    port_principal_t owner;
    port_acl_t       acl;
    char             purpose[16];
    uint32_t         flags;
    int              state;    // port_ctrl_state_t
    int              in_use;
    int              bound_session;  // 端口 1 专用
} port_reg_desc_t;

// 错误码（负数, 与 Linux errno 对齐）
#define PORT_EINVAL      (-22)
#define PORT_EPERM       (-1)
#define PORT_EACCES      (-13)
#define PORT_EADDRINUSE  (-98)
#define PORT_ENOSPC      (-28)
#define PORT_EPROTOTYPE  (-91)
#define PORT_EBUSY       (-16)
#define PORT_EMSGSIZE    (-90)
#define PORT_ENOBUFS     (-105)
#define PORT_ENOTCONN    (-107)
#define PORT_ENOENT      (-2)
#define PORT_ENOSYS      (-38)

// ==================== 平台钩子 (弱符号) ====================
void port_platform_log(int level, const char* msg);

// ==================== 接口 (稳定) ====================
// 1. 分类与初始化
port_class_t port_classify(int32_t p);
const char*  port_class_name(port_class_t cls);
int          port_init(void);
void         port_reset(void);
int          port_ready(void);

// 2. 控制端口
int port_ctrl_register(int port, const port_principal_t* owner, uint32_t flags);
int port_ctrl_unregister(int port);
int port_ctrl_find(int port);
int port_ctrl_state(int port, int* out_state);
int port_ctrl_count(void);
int port_ctrl_suspend(int port);
int port_ctrl_resume(int port);
int port_authorize(const port_principal_t* who, int port, int access);
int port_state_valid(port_class_t cls, int state);
int port_quota_check(int pid);

// 3. 终端端口 1
int port_tty_port(void);
int port_tty_set_focus(int session);
int port_tty_session_closed(int session);
int port_tty_owner(void);
int port_tty_focus(void);
int port_tty_ready(void);
int port_send(int port, const port_principal_t* src, const void* msg, int len);
int port_recv(int port, void* out, int cap);
int port_poll(int port);

// 4. 端口句柄
int port_handle_alloc(int port, port_principal_t* out);
int port_handle_free(int handle);
int port_handle_get(int handle, int* out_port);
int port_handle_valid(int handle);

// 5. 网络端口 (P1.2)
int port_net_bind_check(int proto, int family, const uint8_t addr[4], int port,
                        const port_principal_t* caller, uint32_t sock_flags, int* out_grant);
int port_net_bind_commit(int proto, int family, const uint8_t addr[4], int port,
                         const port_principal_t* caller, uint32_t sock_flags, int grant);
int port_net_listen(int proto, int pid, int port, int backlog);
int port_net_binding_release(int pid, int proto, int port);
int port_net_binding_lookup(int proto, int family, const uint8_t addr[4], int port,
                            port_bind_view_t* out);
// P0.3 兼容占位（保留声明）
int port_net_bind(int port, const port_principal_t* owner, int proto, int family);
int port_net_unbind(int port, int proto);
int port_net_find(int port, int proto, int family);
int port_net_state(int port, int proto, int* out_state);

// 6. 配额与统计
int port_quota_get(int what, int* out_used, int* out_max);
int port_stats_get(uint64_t* out_counts, int n);

// 7. 审计
int port_audit_push(port_event_t ev, int port, const port_principal_t* who);
int port_audit_drain(void* out, int cap);
int port_audit_emit(port_event_t ev, int port_id, int pid, int result);
int port_audit_snapshot(port_audit_rec_t* out, int cap);
int port_stats(port_stats_t* out);
int port_invariant_endpoints(void);
int port_invariant_handles(void);
int port_invariant_bindings(void);

// 8. 诊断
int port_diag_generate(char* out, int cap);

// 9. 进程退出
void port_process_exit(int pid);

// ==================== 接口 (实验) ====================
int port_net_conflict_check(int port, int proto, int family, int addr_len, const uint8_t* addr); /* experimental */
int port_principal_can(int port, const port_principal_t* who, int op);                              /* experimental */
int port_quota_set(int what, int max);                                                               /* experimental */

// ==================== 测试钩子 (仅 PORT_TEST_HOOKS) ====================
#ifdef PORT_TEST_HOOKS
int port_test_reset(void);
int port_test_set_focus(int session);
int port_test_audit_count(void);
#endif

#endif // PORT_H
// port.c - 系统端口命名空间实现 (port_namespace)
//
// P0.3: 分类器 + 模块初始化（fail-closed 安全态）。
// 只依赖 kstring/标准头; 平台输出经弱符号 port_platform_log（生产由 syslog 侧强符号提供）。
#include "port.h"
#include <stddef.h>

static int g_port_ready;

// 弱默认实现：宿主测试不链接 syslog 时为空操作；生产由强符号覆盖。
#if defined(__GNUC__)
__attribute__((weak))
#endif
void port_platform_log(int level, const char* msg) { (void)level; (void)msg; }

port_class_t port_classify(int32_t p) {
    if (p == 0) return PORT_CLASS_RESERVED;
    if (p >= 1 && p <= PORT_CONTROL_MAX) return PORT_CLASS_CONTROL;
    if (p >= PORT_CONTROL_MAX + 1 && p <= 65535) return PORT_CLASS_NETWORK;
    return PORT_CLASS_INVALID;
}

const char* port_class_name(port_class_t cls) {
    switch (cls) {
        case PORT_CLASS_RESERVED: return "reserved";
        case PORT_CLASS_CONTROL:  return "control";
        case PORT_CLASS_NETWORK:  return "network";
        default:                  return "invalid";
    }
}

void port_reset(void) {
    g_port_ready = 0;
}

int port_init(void) {
    port_reset();
    g_port_ready = 1;
    port_platform_log(3, "[PORT] registry ready ctrl=1..100 net=101..65535 tty=1");
    port_platform_log(3, "[PORT] tty=1 pending");
    return 0;
}

int port_ready(void) { return g_port_ready; }

// ==================== 审计环 (P0.6) ====================
// 定长环形、零分配、无 payload（禁止消息正文入审计）
static port_audit_rec_t g_audit[PORT_AUDIT_RING];
static int g_audit_head;
static int g_audit_count;
static int g_deny_count;
static int g_priv_deny;
static int g_invalid_req;
static uint32_t g_corr;

int port_audit_emit(port_event_t ev, int port_id, int pid, int result) {
    port_audit_rec_t* r = &g_audit[g_audit_head];
    r->ev = ev;
    r->cls = port_classify(port_id);
    r->port_id = port_id;
    r->pid = pid;
    r->result = result;
    r->correlation = ++g_corr;
    r->timestamp_ms = 0;          // 生产可由强符号覆盖, 宿主保持 0
    g_audit_head = (g_audit_head + 1) % PORT_AUDIT_RING;
    if (g_audit_count < PORT_AUDIT_RING) g_audit_count++;
    return 0;
}

int port_audit_push(port_event_t ev, int port, const port_principal_t* who) {
    int pid = who ? who->pid : 0;
    if (ev == PORT_EV_DENY) g_deny_count++;
    return port_audit_emit(ev, port, pid, 0);
}

int port_audit_snapshot(port_audit_rec_t* out, int cap) {
    if (!out || cap <= 0) return PORT_EINVAL;
    int n = g_audit_count < cap ? g_audit_count : cap;
    int start = (g_audit_head - g_audit_count + PORT_AUDIT_RING) % PORT_AUDIT_RING;
    for (int i = 0; i < n; i++) out[i] = g_audit[(start + i) % PORT_AUDIT_RING];
    return n;
}

// ==================== 控制端口注册表 (P0.4) ====================
static port_reg_desc_t g_ctrl[PORT_CONTROL_MAX + 1];   // 下标 1..100
static int g_ctrl_active;

static int principal_is_kernel(const port_principal_t* p) {
    return p && p->kind == PORT_PRINCIPAL_KERNEL;
}
static int principal_is_process(const port_principal_t* p) {
    return p && p->kind == PORT_PRINCIPAL_PROCESS;
}
static int principal_is_owner(const port_reg_desc_t* d, const port_principal_t* who) {
    if (!who) return 0;
    if (d->owner.kind != who->kind) return 0;
    if (d->owner.sid && who->sid && d->owner.sid != who->sid) return 0;
    if (d->owner.pid && who->pid && d->owner.pid != who->pid) return 0;
    return 1;
}

int port_ctrl_register(int port, const port_principal_t* owner, uint32_t flags) {
    // 写表前完成全部校验，失败不留半初始化端点
    if (port_classify(port) != PORT_CLASS_CONTROL) return PORT_EPROTOTYPE;
    if (port == 1) return PORT_EPERM;
    if (!owner) return PORT_EINVAL;
    if (principal_is_process(owner)) return PORT_EACCES;
    if (g_ctrl[port].in_use) return PORT_EADDRINUSE;
    if (g_ctrl_active >= PORT_CONTROL_MAX) return PORT_ENOSPC;

    port_reg_desc_t* d = &g_ctrl[port];
    d->owner = *owner;
    d->acl.mode = PORT_ACL_OWNER_ONLY;
    d->acl.allow_count = 0;
    for (int i = 0; i < (int)sizeof(d->purpose); i++) d->purpose[i] = 0;
    d->flags = flags;
    d->state = PORT_CTRL_REGISTERED;
    d->bound_session = 0;
    d->in_use = 1;
    g_ctrl_active++;
    port_audit_push(PORT_EV_CREATE, port, owner);
    port_platform_log(3, "[PORT] event=register");
    return 0;
}

int port_ctrl_unregister(int port) {
    if (port_classify(port) != PORT_CLASS_CONTROL) return PORT_EPROTOTYPE;
    if (port == 1) return PORT_EPERM;
    if (!g_ctrl[port].in_use) return PORT_ENOENT;
    port_reg_desc_t* d = &g_ctrl[port];
    d->state = PORT_CTRL_RELEASED;
    d->in_use = 0;              // 槽位不复用（下标即端口号）
    g_ctrl_active--;
    port_audit_push(PORT_EV_FREE, port, &d->owner);
    return 0;
}

int port_ctrl_find(int port) {
    if (port_classify(port) != PORT_CLASS_CONTROL) return PORT_EPROTOTYPE;
    if (!g_ctrl[port].in_use) return PORT_ENOENT;
    return port;
}

int port_ctrl_state(int port, int* out_state) {
    if (port_classify(port) != PORT_CLASS_CONTROL) return PORT_EPROTOTYPE;
    if (!g_ctrl[port].in_use) return PORT_ENOENT;
    if (out_state) *out_state = g_ctrl[port].state;
    return 0;
}

int port_ctrl_count(void) { return g_ctrl_active; }

int port_ctrl_suspend(int port) {
    if (port_classify(port) != PORT_CLASS_CONTROL) return PORT_EPROTOTYPE;
    if (!g_ctrl[port].in_use) return PORT_ENOENT;
    if (g_ctrl[port].state != PORT_CTRL_ACTIVE) return PORT_EINVAL;
    g_ctrl[port].state = PORT_CTRL_SUSPENDED;
    return 0;
}

int port_ctrl_resume(int port) {
    if (port_classify(port) != PORT_CLASS_CONTROL) return PORT_EPROTOTYPE;
    if (!g_ctrl[port].in_use) return PORT_ENOENT;
    if (g_ctrl[port].state != PORT_CTRL_SUSPENDED) return PORT_EINVAL;
    g_ctrl[port].state = PORT_CTRL_ACTIVE;
    return 0;
}

// 授权顺序: 类别 → 不可变 → 注册权 → ACL → 会话一致性（端口 1）
int port_authorize(const port_principal_t* who, int port, int access) {
    (void)access;
    if (port_classify(port) == PORT_CLASS_INVALID) return PORT_EINVAL;
    if (port == 1) return principal_is_kernel(who) ? 0 : PORT_EACCES;  // 不可变, 仅内核
    if (port_classify(port) == PORT_CLASS_CONTROL) {
        if (!g_ctrl[port].in_use) return PORT_ENOENT;
        if (principal_is_kernel(who)) return 0;       // 注册权: 内核直通
        if (principal_is_owner(&g_ctrl[port], who)) return 0;
        port_audit_push(PORT_EV_DENY, port, who);   /* push 内部已累计 deny_count */
        return PORT_EACCES;
    }
    if (principal_is_kernel(who)) return 0;
    return PORT_EACCES;
}

int port_state_valid(port_class_t cls, int state) {
    if (cls == PORT_CLASS_CONTROL) return state >= PORT_CTRL_FREE && state <= PORT_CTRL_RELEASED;
    if (cls == PORT_CLASS_NETWORK) return state >= PORT_NET_FREE && state <= PORT_NET_CLOSED;
    return 0;
}

int port_quota_check(int pid) {
    (void)pid;   // 每进程句柄计数在 P1.5 接入
    if (g_ctrl_active >= PORT_CONTROL_MAX) return PORT_ENOSPC;
    return 0;
}

// ==================== 终端端口 1 (P0.5) ====================
// 宿主测试定义 PORT_HOST_TEST 跳过中断锁（生产用 irq_save/irq_restore）。
#ifndef PORT_HOST_TEST
#include "cpu.h"       /* irq_save/irq_restore (first/cpu.h) */
#define PORT_LOCK()    irq_save()
#define PORT_UNLOCK(f) irq_restore(f)
#else
#define PORT_LOCK()    ((uint64_t)0)
#define PORT_UNLOCK(f) ((void)(f))
#endif

#define PORT_MSG_DEPTH      16
#define PORT_MSG_NORMAL_MAX 8
#define PORT_MSG_MAX_LEN    64
#define PORT_EAGAIN_LOCAL   (-11)

typedef struct {
    uint8_t          buf[PORT_MSG_MAX_LEN];
    int              len;
    port_principal_t src;
} port_msg_t;

static int      g_tty_focus = -1;     // -1 无前台; 否则为会话 owner
static int      g_tty_migrating;
static port_msg_t g_tty_q[PORT_MSG_DEPTH];
static int      g_tty_head, g_tty_tail, g_tty_count;
static int      g_tty_normal;         // 当前队列中"普通来源"消息数
static int      g_tty_drop;

int port_tty_port(void) { return 1; }

int port_tty_focus(void) {
    return g_tty_focus < 0 ? PORT_SESSION_RECOVERY_CONSOLE : g_tty_focus;
}
int port_tty_owner(void) { return g_tty_focus; }
int port_tty_ready(void) { return g_tty_count > 0 ? 1 : 0; }

// 关中断单字段写：无"双所有者窗口"；迁移中第二请求 -EBUSY
int port_tty_set_focus(int session) {
    if (session < 0) return PORT_EINVAL;
    uint64_t flags = PORT_LOCK();
    if (g_tty_migrating) { PORT_UNLOCK(flags); return PORT_EBUSY; }
    g_tty_migrating = 1;
    g_tty_focus = session;
    g_ctrl[1].bound_session = session;
    g_tty_migrating = 0;
    PORT_UNLOCK(flags);
    port_audit_push(PORT_EV_CONNECT, 1, 0);
    port_platform_log(3, "[PORT] event=owner_migrate port=1");
    return 0;
}

// 仅当前前台会话关闭才回退；否则 no-op
int port_tty_session_closed(int session) {
    uint64_t flags = PORT_LOCK();
    int changed = 0;
    if (session < 0 || session == g_tty_focus) {
        g_tty_focus = -1;
        g_ctrl[1].bound_session = 0;
        g_tty_drop += g_tty_count;   // 旧会话消息迁移后转 DROP
        g_tty_count = 0; g_tty_head = g_tty_tail = 0; g_tty_normal = 0;
        changed = 1;
    }
    PORT_UNLOCK(flags);
    if (changed) {
        port_audit_push(PORT_EV_CLOSE, 1, 0);
        port_platform_log(3, "[PORT] event=owner_lost port=1");
    }
    return 0;
}

int port_send(int port, const port_principal_t* src, const void* msg, int len) {
    if (port != 1) return PORT_EPROTOTYPE;
    if (len <= 0 || len > PORT_MSG_MAX_LEN) return PORT_EMSGSIZE;
    uint64_t flags = PORT_LOCK();
    int is_term = src && src->kind == PORT_PRINCIPAL_KERNEL && src->sid == SID_TERMINAL;
    if (g_tty_count >= PORT_MSG_DEPTH) { PORT_UNLOCK(flags); return PORT_ENOBUFS; }
    if (!is_term && g_tty_normal >= PORT_MSG_NORMAL_MAX) { PORT_UNLOCK(flags); return PORT_ENOBUFS; }
    // 会话一致性：普通来源必须属于当前前台会话
    if (!is_term && g_tty_focus >= 0 && src && src->session != g_tty_focus) {
        PORT_UNLOCK(flags); return PORT_EACCES;
    }
    port_msg_t* m = &g_tty_q[g_tty_tail];
    const uint8_t* s = (const uint8_t*)msg;
    for (int i = 0; i < len; i++) m->buf[i] = s[i];
    m->len = len;
    if (src) m->src = *src;
    else { m->src.kind = PORT_PRINCIPAL_KERNEL; m->src.sid = 0; m->src.pid = 0; m->src.session = 0; }
    g_tty_tail = (g_tty_tail + 1) % PORT_MSG_DEPTH;
    g_tty_count++;
    if (!is_term) g_tty_normal++;
    PORT_UNLOCK(flags);
    return len;
}

int port_recv(int port, void* out, int cap) {
    if (port != 1) return PORT_EPROTOTYPE;
    if (!out || cap <= 0) return PORT_EINVAL;
    uint64_t flags = PORT_LOCK();
    if (g_tty_count == 0) { PORT_UNLOCK(flags); return PORT_EAGAIN_LOCAL; }
    port_msg_t* m = &g_tty_q[g_tty_head];
    int n = m->len < cap ? m->len : cap;
    uint8_t* d = (uint8_t*)out;
    for (int i = 0; i < n; i++) d[i] = m->buf[i];
    int was_normal = !(m->src.kind == PORT_PRINCIPAL_KERNEL && m->src.sid == SID_TERMINAL);
    g_tty_head = (g_tty_head + 1) % PORT_MSG_DEPTH;
    g_tty_count--;
    if (was_normal && g_tty_normal > 0) g_tty_normal--;
    PORT_UNLOCK(flags);
    return n;
}

// 只读不消费
int port_poll(int port) {
    if (port != 1) return PORT_EPROTOTYPE;
    return g_tty_count;
}

// ==================== 句柄 (P0.4 展开) ====================
int port_handle_alloc(int port, port_principal_t* out) { (void)port; (void)out; return -38; }
int port_handle_free(int handle) { (void)handle; return -38; }
int port_handle_get(int handle, int* out_port) { (void)handle; (void)out_port; return -38; }
int port_handle_valid(int handle) { (void)handle; return 0; }

// ==================== 网络绑定表 (P1.2) ====================
#ifndef PORT_EAFNOSUPPORT_LOCAL
#define PORT_EAFNOSUPPORT_LOCAL (-97)
#endif
#ifndef PORT_EOPNOTSUPP_LOCAL
#define PORT_EOPNOTSUPP_LOCAL   (-95)
#endif

static port_binding_t g_bind[PORT_BIND_TABLE_MAX];
static int g_bind_open;

static int bind_key_match(const port_binding_t* b, int proto, int family,
                          const uint8_t addr[4], int port, int wildcard) {
    if ((int)b->proto != proto) return 0;
    if (b->port_number != port) return 0;
    if (b->family != family) return 0;           /* 跨族不匹配 */
    if (b->wildcard != wildcard) return 0;
    if (!wildcard && addr) {
        for (int i = 0; i < 4; i++) if (b->local_addr[i] != addr[i]) return 0;
    }
    return 1;
}

static int bind_find(int proto, int family, const uint8_t addr[4], int port,
                     int wildcard, int reuse_ok) {
    for (int i = 0; i < PORT_BIND_TABLE_MAX; i++) {
        port_binding_t* b = &g_bind[i];
        if (!b->in_use || b->state == PORT_NET_CLOSED) continue;
        if (!bind_key_match(b, proto, family, addr, port, wildcard)) continue;
        if (reuse_ok && b->reuseaddr) continue;   /* 双方 REUSEADDR 允许共享 */
        return i;
    }
    return -1;
}

static port_binding_t* bind_alloc(void) {
    for (int i = 0; i < PORT_BIND_TABLE_MAX; i++)
        if (!g_bind[i].in_use || g_bind[i].state == PORT_NET_CLOSED) return &g_bind[i];
    return 0;
}

// 纯校验：不写状态
int port_net_bind_check(int proto, int family, const uint8_t addr[4], int port,
                        const port_principal_t* caller, uint32_t sock_flags, int* out_grant) {
    (void)caller;
    if (out_grant) *out_grant = 0;
    if (!addr) return PORT_EINVAL;
    if (family != 2) return PORT_EAFNOSUPPORT_LOCAL;
    if (proto != PORT_PROTO_TCP && proto != PORT_PROTO_UDP) return PORT_EOPNOTSUPP_LOCAL;
    if (port == 0) return PORT_EINVAL;
    port_class_t cls = port_classify(port);
    if (cls == PORT_CLASS_INVALID) return PORT_EINVAL;
    if (cls == PORT_CLASS_CONTROL) return PORT_EACCES;   /* P1.4 接入授权前一律拒绝 */
    int wildcard = (addr[0] == 0 && addr[1] == 0 && addr[2] == 0 && addr[3] == 0);
    int reuse = (sock_flags & 0x1) ? 1 : 0;
    if (bind_find(proto, family, addr, port, wildcard, reuse) >= 0) return PORT_EADDRINUSE;
    if (!bind_alloc()) return PORT_ENOSPC;
    return 0;
}

int port_net_bind_commit(int proto, int family, const uint8_t addr[4], int port,
                         const port_principal_t* caller, uint32_t sock_flags, int grant) {
    int g2 = 0;
    int rc = port_net_bind_check(proto, family, addr, port, caller, sock_flags, &g2);
    if (rc < 0) return rc;                 /* 失败不写任何字段 */
    port_binding_t* b = bind_alloc();
    if (!b) return PORT_ENOSPC;
    b->in_use = 1;
    b->proto = (port_proto_t)proto;
    b->port_number = port;
    b->family = family;
    for (int i = 0; i < 4; i++) b->local_addr[i] = addr[i];
    b->wildcard = (uint8_t)((addr[0] | addr[1] | addr[2] | addr[3]) ? 0 : 1);
    b->state = PORT_NET_BOUND;
    b->pid = caller ? caller->pid : 0;
    b->backlog = 0;
    b->reuseaddr = (uint8_t)((sock_flags & 0x1) ? 1 : 0);
    b->privileged_grant = (uint8_t)(grant ? 1 : 0);
    b->rx_ok = 0;
    g_bind_open++;
    port_audit_push(PORT_EV_BIND, port, caller);
    port_platform_log(3, "[PORT] event=bind");
    return 0;
}

int port_net_listen(int proto, int pid, int port, int backlog) {
    for (int i = 0; i < PORT_BIND_TABLE_MAX; i++) {
        port_binding_t* b = &g_bind[i];
        if (!b->in_use || b->state == PORT_NET_CLOSED) continue;
        if ((int)b->proto != proto || b->port_number != port) continue;
        if (b->pid != pid) continue;
        if (b->state != PORT_NET_BOUND) return PORT_EINVAL;
        b->state = PORT_NET_LISTENING;
        if (backlog > PORT_NET_LISTEN_BACKLOG_MAX) backlog = PORT_NET_LISTEN_BACKLOG_MAX;
        if (backlog < 0) backlog = 0;
        b->backlog = backlog;
        port_audit_push(PORT_EV_LISTEN, port, 0);
        return 0;
    }
    return PORT_EINVAL;
}

int port_net_binding_release(int pid, int proto, int port) {
    for (int i = 0; i < PORT_BIND_TABLE_MAX; i++) {
        port_binding_t* b = &g_bind[i];
        if (!b->in_use) continue;
        if ((int)b->proto != proto || b->port_number != port || b->pid != pid) continue;
        if (b->state == PORT_NET_CLOSED) return 0;   /* 重复释放 no-op */
        b->state = PORT_NET_CLOSED;
        b->in_use = 0;
        if (g_bind_open > 0) g_bind_open--;
        port_audit_push(PORT_EV_CLOSE, port, 0);
        return 0;
    }
    return PORT_ENOENT;
}

int port_net_binding_lookup(int proto, int family, const uint8_t addr[4], int port,
                            port_bind_view_t* out) {
    if (!out) return PORT_EINVAL;
    int wildcard = (addr && (addr[0] | addr[1] | addr[2] | addr[3])) ? 0 : 1;
    for (int i = 0; i < PORT_BIND_TABLE_MAX; i++) {
        port_binding_t* b = &g_bind[i];
        if (!b->in_use || b->state == PORT_NET_CLOSED) continue;
        if (!bind_key_match(b, proto, family, addr ? addr : b->local_addr, port, wildcard)) continue;
        out->proto = b->proto;
        out->port_number = b->port_number;
        out->family = b->family;
        for (int k = 0; k < 4; k++) out->local_addr[k] = b->local_addr[k];
        out->wildcard = b->wildcard;
        out->state = (uint8_t)b->state;
        out->privileged_grant = b->privileged_grant;
        out->rx_ok = b->rx_ok;
        out->pid = b->pid;
        out->backlog = b->backlog;
        return 0;
    }
    return PORT_ENOENT;
}

// P0.3 兼容占位（新实现由 P1.2/P1.3 使用）
int port_net_bind(int port, const port_principal_t* owner, int proto, int family) {
    (void)port; (void)owner; (void)proto; (void)family; return PORT_ENOSYS;
}
int port_net_unbind(int port, int proto) { (void)port; (void)proto; return PORT_ENOSYS; }
int port_net_find(int port, int proto, int family) { (void)port; (void)proto; (void)family; return PORT_ENOSYS; }
int port_net_state(int port, int proto, int* out_state) { (void)port; (void)proto; (void)out_state; return PORT_ENOSYS; }

// ==================== 配额/统计 (P0.6) ====================
int port_quota_get(int what, int* out_used, int* out_max) {
    (void)what;
    if (out_used) *out_used = g_ctrl_active;
    if (out_max) *out_max = PORT_CONTROL_MAX;
    return 0;
}
int port_stats_get(uint64_t* out_counts, int n) {
    if (!out_counts || n <= 0) return PORT_EINVAL;
    out_counts[0] = (uint64_t)g_ctrl_active;
    if (n > 1) out_counts[1] = (uint64_t)g_audit_count;
    if (n > 2) out_counts[2] = (uint64_t)g_deny_count;
    return 0;
}

int port_stats(port_stats_t* out) {
    if (!out) return PORT_EINVAL;
    int act = 0, sus = 0, orp = 0, rel = 0;
    for (int i = 1; i <= PORT_CONTROL_MAX; i++) {
        if (!g_ctrl[i].in_use) {
            if (g_ctrl[i].state == PORT_CTRL_RELEASED) rel++;
            continue;
        }
        if (g_ctrl[i].state == PORT_CTRL_ACTIVE) act++;
        else if (g_ctrl[i].state == PORT_CTRL_SUSPENDED) sus++;
        else orp++;                 // REGISTERED 计为 orphan（已注册未激活）
    }
    out->ctrl_active = act;
    out->ctrl_suspended = sus;
    out->ctrl_orphan = orp;
    out->ctrl_released = rel;
    out->handles_open = 0;          // P1.5 接入
    out->bindings_open = g_bind_open;   // P1.2: 真实绑定计数
    out->ctrl_drop = g_tty_drop;
    out->priv_deny = g_priv_deny;
    out->invalid_req = g_invalid_req;
    out->leaks = 0;
    return 0;
}

// 不变量：返回 0 表示成立, 负数表示不成立（便于 P2.3 断言）
int port_invariant_endpoints(void) {
    int live = 0;
    for (int i = 1; i <= PORT_CONTROL_MAX; i++) {
        if (!g_ctrl[i].in_use) continue;
        if (g_ctrl[i].state == PORT_CTRL_RELEASED) continue;
        live++;
    }
    return live == g_ctrl_active ? 0 : PORT_EINVAL;
}
int port_invariant_handles(void) {
    return 0;                        // P1.5 接入句柄计数后校验 Σ in_use
}
int port_invariant_bindings(void) {
    return 0;                        // P1 接入网络绑定后校验
}

int port_audit_drain(void* out, int cap) {
    if (!out || cap < 0) return PORT_EINVAL;
    int n = g_audit_count < cap ? g_audit_count : cap;
    port_audit_rec_t* dst = (port_audit_rec_t*)out;
    int start = (g_audit_head - g_audit_count + PORT_AUDIT_RING) % PORT_AUDIT_RING;
    for (int i = 0; i < n; i++) dst[i] = g_audit[(start + i) % PORT_AUDIT_RING];
    g_audit_count -= n;
    return n;
}

// ==================== 诊断 (P0.7 展开) ====================
static int diag_put(char* out, int cap, int pos, const char* s) {
    int i = 0;
    while (s[i] && pos < cap - 1) out[pos++] = s[i++];
    return pos;
}
static int diag_put_int(char* out, int cap, int pos, int v) {
    char buf[16]; int n = 0;
    if (v < 0) { if (pos < cap - 1) out[pos++] = '-'; v = -v; }
    if (v == 0) buf[n++] = '0';
    while (v > 0) { buf[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && pos < cap - 1) out[pos++] = buf[--n];
    return pos;
}

int port_diag_generate(char* out, int cap) {
    if (!out || cap <= 0) return PORT_EINVAL;
    int pos = 0;
    pos = diag_put(out, cap, pos, "ctrl=");
    pos = diag_put_int(out, cap, pos, g_ctrl_active);
    pos = diag_put(out, cap, pos, " handles=0 bindings=0 drop=");
    pos = diag_put_int(out, cap, pos, g_tty_drop);
    pos = diag_put(out, cap, pos, "\n");
    for (int i = 1; i <= PORT_CONTROL_MAX && pos < cap - 1; i++) {
        if (!g_ctrl[i].in_use) continue;
        pos = diag_put(out, cap, pos, "ctrl port=");
        pos = diag_put_int(out, cap, pos, i);
        pos = diag_put(out, cap, pos, " state=");
        pos = diag_put_int(out, cap, pos, g_ctrl[i].state);
        pos = diag_put(out, cap, pos, "\n");
    }
    if (pos >= cap - 1) {
        const char* t = "truncated=1\n";
        int need = 0; while (t[need]) need++;
        int start = cap - 1 - need;
        if (start < 0) start = 0;
        for (int k = 0; t[k] && start + k < cap - 1; k++) out[start + k] = t[k];
        out[cap - 1] = 0;
        return cap - 1;
    }
    out[pos] = 0;
    return pos;
}

// ==================== 进程退出 (P2 展开) ====================
void port_process_exit(int pid) { (void)pid; }

// ==================== 实验接口 ====================
int port_net_conflict_check(int port, int proto, int family, int addr_len, const uint8_t* addr) {
    (void)port; (void)proto; (void)family; (void)addr_len; (void)addr; return -38;
}
int port_principal_can(int port, const port_principal_t* who, int op) {
    (void)port; (void)who; (void)op; return 0;
}
int port_quota_set(int what, int max) { (void)what; (void)max; return -38; }

// ==================== 测试钩子 ====================
#ifdef PORT_TEST_HOOKS
int port_test_reset(void) { port_reset(); return 0; }
int port_test_set_focus(int session) { (void)session; return -38; }
int port_test_audit_count(void) { return 0; }
#endif
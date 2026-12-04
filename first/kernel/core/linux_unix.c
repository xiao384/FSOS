// linux_unix.c - AF_UNIX Unix domain socket 实现 (B1-T2)
//
// 维护端点表 g_endpoints[] 与通道对表 g_pairs[]。
// 每个 pair 包含两个环形缓冲区 (A→B 和 B→A), 实现双向字节流。
// socketpair 创建两个端点共享一个 pair; 独立 endpoint 也分配一个 pair 供缓冲。
#include "linux_unix.h"
#include "linux_epoll.h"   // T5.2: 读写后通知 epoll 就绪
#include "syslog.h"
#include <stddef.h>
#include <string.h>

typedef struct {
    int head;
    int tail;
} linux_unix_ring_t;

typedef struct {
    int in_use;
    int pair_idx;
    int is_a;       // 1=A端, 0=B端
    int closed;     // 本端已关闭
    int connected;  // 已 connect (AF_UNIX socket 连接到 X11 服务器)
} linux_unix_endpoint_t;

typedef struct {
    int in_use;
    linux_unix_ring_t a2b;
    linux_unix_ring_t b2a;
    uint8_t buf_a2b[LINUX_UNIX_BUF_SIZE];
    uint8_t buf_b2a[LINUX_UNIX_BUF_SIZE];
    int closed_a;
    int closed_b;
    int a2b_fds[LINUX_UNIX_MAX_FDS];
    int a2b_fd_count;
    int b2a_fds[LINUX_UNIX_MAX_FDS];
    int b2a_fd_count;
} linux_unix_pair_t;

static linux_unix_endpoint_t g_endpoints[LINUX_UNIX_MAX_ENDPOINTS];
static linux_unix_pair_t     g_pairs[LINUX_UNIX_MAX_PAIRS];

static int ring_write(linux_unix_ring_t* r, uint8_t* buf, const void* data, int len) {
    const uint8_t* p = (const uint8_t*)data;
    int written = 0;
    while (written < len) {
        int next_tail = (r->tail + 1) % LINUX_UNIX_BUF_SIZE;
        if (next_tail == r->head) break;
        buf[r->tail] = p[written];
        r->tail = next_tail;
        written++;
    }
    return written;
}

static int ring_read(linux_unix_ring_t* r, const uint8_t* buf, void* out, int len) {
    uint8_t* p = (uint8_t*)out;
    int n = 0;
    while (n < len && r->head != r->tail) {
        p[n] = buf[r->head];
        r->head = (r->head + 1) % LINUX_UNIX_BUF_SIZE;
        n++;
    }
    return n;
}

static int ep_alloc(void) {
    for (int i = 0; i < LINUX_UNIX_MAX_ENDPOINTS; i++) {
        if (!g_endpoints[i].in_use) {
            g_endpoints[i].in_use = 1;
            g_endpoints[i].pair_idx = -1;
            g_endpoints[i].is_a = 0;
            g_endpoints[i].closed = 0;
            g_endpoints[i].connected = 0;
            return i;
        }
    }
    return -1;
}

static int pair_alloc(void) {
    for (int i = 0; i < LINUX_UNIX_MAX_PAIRS; i++) {
        if (!g_pairs[i].in_use) {
            g_pairs[i].in_use = 1;
            g_pairs[i].a2b.head = g_pairs[i].a2b.tail = 0;
            g_pairs[i].b2a.head = g_pairs[i].b2a.tail = 0;
            g_pairs[i].closed_a = 0;
            g_pairs[i].closed_b = 0;
            g_pairs[i].a2b_fd_count = 0;
            g_pairs[i].b2a_fd_count = 0;
            return i;
        }
    }
    return -1;
}

int linux_unix_socketpair(int out_fds[2]) {
    int pi = pair_alloc();
    if (pi < 0) return -24;
    int ea = ep_alloc();
    if (ea < 0) { g_pairs[pi].in_use = 0; return -24; }
    int eb = ep_alloc();
    if (eb < 0) { g_pairs[pi].in_use = 0; g_endpoints[ea].in_use = 0; return -24; }
    g_endpoints[ea].pair_idx = pi;
    g_endpoints[ea].is_a = 1;
    g_endpoints[eb].pair_idx = pi;
    g_endpoints[eb].is_a = 0;
    out_fds[0] = -(LINUX_FD_UNIX_BASE + ea);
    out_fds[1] = -(LINUX_FD_UNIX_BASE + eb);
    return 0;
}

int linux_unix_alloc_endpoint(void) {
    int ei = ep_alloc();
    if (ei < 0) return 0;
    int pi = pair_alloc();
    if (pi < 0) { g_endpoints[ei].in_use = 0; return 0; }
    g_endpoints[ei].pair_idx = pi;
    g_endpoints[ei].is_a = 1;
    return -(LINUX_FD_UNIX_BASE + ei);
}

int linux_unix_read(int v, void* buf, int len) {
    if (!LINUX_FD_IS_UNIX(v)) return -9;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return -9;
    if (!g_endpoints[ei].in_use) return -9;
    int pi = g_endpoints[ei].pair_idx;
    if (pi < 0 || !g_pairs[pi].in_use) return -9;
    linux_unix_ring_t* r = g_endpoints[ei].is_a ? &g_pairs[pi].b2a : &g_pairs[pi].a2b;
    const uint8_t* src = g_endpoints[ei].is_a ? g_pairs[pi].buf_b2a : g_pairs[pi].buf_a2b;
    int n = ring_read(r, src, buf, len);
    if (n == 0) {
        int peer_closed = g_endpoints[ei].is_a ? g_pairs[pi].closed_b : g_pairs[pi].closed_a;
        if (peer_closed) return 0;
        return -11;
    }
    // T5.2: 缓冲区仍有剩余数据 -> 通知本端继续可读
    if (r->head != r->tail) linux_epoll_notify_ready(v, EPOLLIN);
    return n;
}

int linux_unix_write(int v, const void* data, int len) {
    if (!LINUX_FD_IS_UNIX(v)) return -9;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return -9;
    if (!g_endpoints[ei].in_use) return -9;
    if (g_endpoints[ei].closed) return -32;
    int pi = g_endpoints[ei].pair_idx;
    if (pi < 0 || !g_pairs[pi].in_use) return -9;
    int peer_closed = g_endpoints[ei].is_a ? g_pairs[pi].closed_b : g_pairs[pi].closed_a;
    if (peer_closed) return -32;
    linux_unix_ring_t* r = g_endpoints[ei].is_a ? &g_pairs[pi].a2b : &g_pairs[pi].b2a;
    uint8_t* dst = g_endpoints[ei].is_a ? g_pairs[pi].buf_a2b : g_pairs[pi].buf_b2a;
    int n = ring_write(r, dst, data, len);
    if (n == 0) return -11;
    // T5.2: 写入成功 -> 通知对端可读, 唤醒等待中的 epoll_wait
    {
        int peer = 0;
        for (int i = 0; i < LINUX_UNIX_MAX_ENDPOINTS; i++) {
            if (i != ei && g_endpoints[i].in_use && g_endpoints[i].pair_idx == pi) {
                peer = -(LINUX_FD_UNIX_BASE + i);
                break;
            }
        }
        if (peer) linux_epoll_notify_ready(peer, EPOLLIN);
    }
    return n;
}

void linux_unix_close(int v) {
    if (!LINUX_FD_IS_UNIX(v)) return;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return;
    if (!g_endpoints[ei].in_use) return;
    int pi = g_endpoints[ei].pair_idx;
    if (pi >= 0 && g_pairs[pi].in_use) {
        if (g_endpoints[ei].is_a) g_pairs[pi].closed_a = 1;
        else g_pairs[pi].closed_b = 1;
        if (g_pairs[pi].closed_a && g_pairs[pi].closed_b)
            g_pairs[pi].in_use = 0;
    }
    g_endpoints[ei].in_use = 0;
}

int linux_unix_connect(int v, const char* path) {
    if (!LINUX_FD_IS_UNIX(v)) return -2;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return -2;
    if (!g_endpoints[ei].in_use) return -2;
    if (path && strcmp(path, "/tmp/.X11-unix/X0") == 0) {
        g_endpoints[ei].connected = 1;
        return 0;
    }
    syslog(SYSLOG_WARN, "[linux_unix] connect 路径未识别: %s", path ? path : "(null)");
    return -2;
}

int linux_unix_is_connected(int v) {
    if (!LINUX_FD_IS_UNIX(v)) return 0;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return 0;
    if (!g_endpoints[ei].in_use) return 0;
    return g_endpoints[ei].connected;
}

int linux_unix_sendmsg(int v, const void* data, int len,
                       const int* fds, int fd_count, int flags) {
    (void)flags;
    if (!LINUX_FD_IS_UNIX(v)) return -9;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return -9;
    if (!g_endpoints[ei].in_use) return -9;
    if (g_endpoints[ei].closed) return -32;
    int pi = g_endpoints[ei].pair_idx;
    if (pi < 0 || !g_pairs[pi].in_use) return -9;
    int peer_closed = g_endpoints[ei].is_a ? g_pairs[pi].closed_b : g_pairs[pi].closed_a;
    if (peer_closed) return -32;
    int is_a = g_endpoints[ei].is_a;
    linux_unix_ring_t* r = is_a ? &g_pairs[pi].a2b : &g_pairs[pi].b2a;
    uint8_t* dst = is_a ? g_pairs[pi].buf_a2b : g_pairs[pi].buf_b2a;
    int n = ring_write(r, dst, data, len);
    if (n == 0 && len > 0) return -11;
    if (fds && fd_count > 0) {
        int* pending = is_a ? g_pairs[pi].a2b_fds : g_pairs[pi].b2a_fds;
        int* pcount = is_a ? &g_pairs[pi].a2b_fd_count : &g_pairs[pi].b2a_fd_count;
        for (int i = 0; i < fd_count && *pcount < LINUX_UNIX_MAX_FDS; i++)
            pending[(*pcount)++] = fds[i];
    }
    return n;
}

int linux_unix_recvmsg(int v, void* buf, int len,
                       int* out_fds, int* out_fd_count, int flags) {
    (void)flags;
    if (!LINUX_FD_IS_UNIX(v)) return -9;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return -9;
    if (!g_endpoints[ei].in_use) return -9;
    int pi = g_endpoints[ei].pair_idx;
    if (pi < 0 || !g_pairs[pi].in_use) return -9;
    int is_a = g_endpoints[ei].is_a;
    linux_unix_ring_t* r = is_a ? &g_pairs[pi].b2a : &g_pairs[pi].a2b;
    const uint8_t* src = is_a ? g_pairs[pi].buf_b2a : g_pairs[pi].buf_a2b;
    int n = ring_read(r, src, buf, len);
    if (out_fd_count) *out_fd_count = 0;
    if (n > 0 && out_fds && out_fd_count) {
        int* pending = is_a ? g_pairs[pi].b2a_fds : g_pairs[pi].a2b_fds;
        int* pcount = is_a ? &g_pairs[pi].b2a_fd_count : &g_pairs[pi].a2b_fd_count;
        int take = *pcount;
        if (take > LINUX_UNIX_MAX_FDS) take = LINUX_UNIX_MAX_FDS;
        for (int i = 0; i < take; i++) out_fds[i] = pending[i];
        *out_fd_count = take;
        *pcount = 0;
    }
    if (n == 0) {
        int peer_closed = is_a ? g_pairs[pi].closed_b : g_pairs[pi].closed_a;
        if (peer_closed) return 0;
        return -11;
    }
    return n;
}

void linux_unix_reset(void) {
    for (int i = 0; i < LINUX_UNIX_MAX_ENDPOINTS; i++)
        g_endpoints[i].in_use = 0;
    for (int i = 0; i < LINUX_UNIX_MAX_PAIRS; i++)
        g_pairs[i].in_use = 0;
}
// ---- T2.4: 服务端端点与可读查询 ----

int linux_unix_pending(int v) {
    if (!LINUX_FD_IS_UNIX(v)) return -9;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return -9;
    if (!g_endpoints[ei].in_use) return -9;
    int pi = g_endpoints[ei].pair_idx;
    if (pi < 0 || !g_pairs[pi].in_use) return -9;
    linux_unix_ring_t* r = g_endpoints[ei].is_a ? &g_pairs[pi].b2a : &g_pairs[pi].a2b;
    int n = r->tail - r->head;
    if (n < 0) n += LINUX_UNIX_BUF_SIZE;
    return n;
}

int linux_unix_alloc_server_endpoint(void) {
    int ei = ep_alloc();
    if (ei < 0) return 0;
    int pi = pair_alloc();
    if (pi < 0) { g_endpoints[ei].in_use = 0; return 0; }
    g_endpoints[ei].pair_idx = pi;
    g_endpoints[ei].is_a = 1;
    g_endpoints[ei].connected = 1;      // 服务端视为可通信
    return -(LINUX_FD_UNIX_BASE + ei);
}

int linux_unix_peer_connected(int v) {
    if (!LINUX_FD_IS_UNIX(v)) return 0;
    int ei = LINUX_UNIX_IDX(v);
    if (ei < 0 || ei >= LINUX_UNIX_MAX_ENDPOINTS) return 0;
    if (!g_endpoints[ei].in_use) return 0;
    if (g_endpoints[ei].connected) return 1;
    int pi = g_endpoints[ei].pair_idx;
    if (pi < 0 || !g_pairs[pi].in_use) return 0;
    int peer_closed = g_endpoints[ei].is_a ? g_pairs[pi].closed_b : g_pairs[pi].closed_a;
    return !peer_closed;
}

int linux_unix_socketpair_connected(int pair[2]) {
    if (!pair) return 0;
    if (!LINUX_FD_IS_UNIX(pair[0]) || !LINUX_FD_IS_UNIX(pair[1])) return 0;
    return linux_unix_peer_connected(pair[0]) && linux_unix_peer_connected(pair[1]);
}

int linux_unix_poll(int v, int events) {
    if (!LINUX_FD_IS_UNIX(v)) return 0x20;
    linux_unix_endpoint_t* e = &g_endpoints[LINUX_UNIX_IDX(v)];
    if (!e->in_use || e->pair_idx < 0 || !g_pairs[e->pair_idx].in_use) return 0x20;
    linux_unix_pair_t* p = &g_pairs[e->pair_idx];
    linux_unix_ring_t* rx = e->is_a ? &p->b2a : &p->a2b;
    linux_unix_ring_t* tx = e->is_a ? &p->a2b : &p->b2a;
    int closed = e->is_a ? p->closed_b : p->closed_a;
    int ready = closed ? 0x10 : 0;
    if (rx->head != rx->tail || closed) ready |= events & (0x01 | 0x40);
    if (!closed && (tx->tail + 1) % LINUX_UNIX_BUF_SIZE != tx->head)
        ready |= events & (0x04 | 0x100);
    if (closed) ready |= events & 0x2000;
    return ready;
}

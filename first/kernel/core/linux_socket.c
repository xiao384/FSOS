// linux_socket.c - socket 系统调用桥接实现 (P3)
//
// 将 Linux socket 系列 syscall 桥接到 FSOS net.c 的 TCP 协议栈。
// 维护一个内核态 socket 连接表 g_sockets[], 每个 socket fd 对应一个 net_tcp 连接句柄。
// fd 编码: ctx->fds[fd] = -(LINUX_FD_SOCKET_BASE + idx), idx 为 g_sockets 下标。
#include "linux_socket.h"
#include "linux.h"
#include "net.h"
#include "uaccess.h"
#include "linux_unix.h"
#include "linux_epoll.h"
#include "port.h"          /* P0.8: bind/listen 最小真实化 */
#include "idt.h"
#include "sched.h"
#include <stdint.h>
#include <stddef.h>

extern int linux_fd_poll(int v, int events);

typedef struct {
    int      in_use;
    void*    conn;       // net_tcp 连接句柄 (NULL=未连接)
    uint32_t conn_gen;   // P0B.5: 分配时连接槽代次快照 (断网/复用后不匹配 -> ENOTCONN)
    int      domain;     // AF_INET=2, AF_INET6=10
    int      type;       // SOCK_STREAM=1, SOCK_DGRAM=2
    int      connected;  // 1=已 connect
    uint8_t  peer_ip[4]; // 对端 IP (connect 时记录)
    uint16_t peer_port;  // 对端端口
    /* P0.8 最小真实化字段（P1.1 再追加 listening/backlog/reuseaddr/nodelay 等） */
    uint8_t  proto;       // 1=TCP / 2=UDP
    int32_t  local_port;  // bind 后本机端口
    uint8_t  local_addr[4];
    uint8_t  bound;       // 1=已 bind
    uint8_t  nodelay;     // P0.8: TCP_NODELAY 落值（P1.1 复用）
    /* P1.1: 身份与选项落值 */
    uint8_t  wildcard;    // 1=绑定通配地址 0.0.0.0
    uint8_t  listening;   // 1=已 listen
    uint8_t  backlog;     // listen backlog (<=8)
    uint8_t  reuseaddr;   // SO_REUSEADDR
    uint8_t  reuseport;   // SO_REUSEPORT
    uint32_t bind_gen;    // 绑定代次（P1.2 用）
    uint8_t nonblock;
    uint8_t error_latched;
    int error;
} linux_socket_t;

static linux_socket_t g_sockets[LINUX_SOCKET_MAX];

static int sock_alloc(void) {
    for (int i = 0; i < LINUX_SOCKET_MAX; i++) {
        if (!g_sockets[i].in_use) {
            g_sockets[i].in_use = 1;
            g_sockets[i].conn = 0;
            g_sockets[i].conn_gen = 0;
            g_sockets[i].domain = 0;
            g_sockets[i].type = 0;
            g_sockets[i].connected = 0;
            g_sockets[i].proto = 0;
            g_sockets[i].local_port = 0;
            g_sockets[i].local_addr[0] = g_sockets[i].local_addr[1] = 0;
            g_sockets[i].local_addr[2] = g_sockets[i].local_addr[3] = 0;
            g_sockets[i].bound = 0;
            g_sockets[i].nodelay = 0;
            g_sockets[i].wildcard = 0;
            g_sockets[i].listening = 0;
            g_sockets[i].backlog = 0;
            g_sockets[i].reuseaddr = 0;
            g_sockets[i].reuseport = 0;
            g_sockets[i].bind_gen = 0;
            g_sockets[i].nonblock = 0;
            g_sockets[i].error_latched = 0;
            g_sockets[i].error = 0;
            return i;
        }
    }
    return -1;
}

static linux_socket_t* sock_get(int idx) {
    if (idx < 0 || idx >= LINUX_SOCKET_MAX) return 0;
    if (!g_sockets[idx].in_use) return 0;
    return &g_sockets[idx];
}

static int ctx_fd_alloc(linux_ctx_t* ctx) {
    if (!ctx) return -1;
    for (int i = 0; i < LINUX_FD_MAX; i++)
        if (ctx->fds[i] == LINUX_FD_NONE) return i;
    return -1;
}

int linux_socket_fcntl(int v, int cmd, uint64_t arg) {
    if (!LINUX_FD_IS_SOCKET(v)) return -95;
    linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
    if (!s) return -9;
    if (cmd == 3) return 2 | (s->nonblock ? 0x800 : 0); // F_GETFL, O_RDWR
    if (cmd == 4) { s->nonblock = (arg & 0x800) != 0; return 0; }
    return -22;
}

int linux_socket_poll(int v, int events) {
    if (LINUX_FD_IS_UNIX(v)) return linux_unix_poll(v, events);
    if (!LINUX_FD_IS_SOCKET(v)) return -95;
    linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
    if (!s) return 0x20; // POLLNVAL
    if (!s->conn) return 0x10; // unconnected stream
    int ready = net_tcp_generation(s->conn) == s->conn_gen ? net_tcp_poll(s->conn) : 0x18;
    if ((ready & 0x08) && !s->error_latched) {
        s->error = net_tcp_error(s->conn);
        if (!s->error) s->error = s->connected ? 104 : 111;
        s->error_latched = 1;
    }
    if (ready & 0x04) s->connected = 1;
    int result = (ready & events) | (ready & 0x38);
    if (ready & 0x01) result |= events & 0x40;  // POLLRDNORM
    if (ready & 0x04) result |= events & 0x100; // POLLWRNORM
    if (ready & 0x10) result |= events & 0x2000; // POLLRDHUP
    return result;
}

typedef struct { int32_t fd; int16_t events, revents; } linux_pollfd_t;

// Linux socklen_t is 32-bit, even in the x86-64 ABI. Validate all output first.
static int socket_copy_result(uint64_t data_arg, uint64_t length_arg,
                              const void* source, uint32_t full_length, int address) {
    uint32_t* length = (uint32_t*)(uintptr_t)length_arg;
    uint8_t* data = (uint8_t*)(uintptr_t)data_arg;
    if (!length || !uaccess_ok(length, 4) || !uaccess_write_ok(length, 4)) return -14;
    uint32_t requested = *length;
    if (requested > 0x7fffffffu) return -22;
    uint32_t copied = requested < full_length ? requested : full_length;
    if (copied && (!data || !uaccess_write_ok(data, copied))) return -14;
    for (uint32_t i=0; i<copied; i++) data[i] = ((const uint8_t*)source)[i];
    *length = address ? full_length : copied;
    return 0;
}

static int socket_poll_wait(linux_ctx_t* ctx, linux_pollfd_t* fds, uint64_t count,
                            int64_t timeout_ms, int kernel_fds) {
    if (!ctx) return -9;
    if (count > LINUX_FD_MAX) return -22;
    if (count && !kernel_fds && (!fds || !uaccess_ok(fds, (unsigned long)(count * sizeof(*fds))) ||
                          !uaccess_write_ok(fds, (unsigned long)(count * sizeof(*fds)))))
        return -14;
    uint32_t last = get_ticks();
    uint64_t elapsed = 0;
    for (;;) {
        net_poll();
        int ready_count = 0;
        for (uint64_t i = 0; i < count; i++) {
            int fd = fds[i].fd, ready = 0;
            if (fd >= 0) {
                if (fd >= LINUX_FD_MAX || ctx->fds[fd] == LINUX_FD_NONE) ready = 0x20;
                else if (LINUX_FD_IS_SOCKETLIKE(ctx->fds[fd]))
                    ready = linux_socket_poll(ctx->fds[fd], fds[i].events);
                else ready = linux_fd_poll(ctx->fds[fd], fds[i].events);
            }
            if (ready < 0) return ready;
            fds[i].revents = (int16_t)ready;
            int matches = ready;
            if (kernel_fds) { // select observes HUP as readable and ERR as readable/writable.
                matches = ready & (fds[i].events | 0x20);
                if (fds[i].events & 1) matches |= ready & 0x18;
                if (fds[i].events & 4) matches |= ready & 0x08;
            }
            if (matches) ready_count++;
        }
        if (ready_count) return ready_count;
        uint32_t now = get_ticks();
        elapsed += (uint32_t)(now - last);
        last = now;
        if (timeout_ms >= 0 && elapsed >= (uint64_t)timeout_ms) return 0;
        uint32_t delay = 2;
        if (timeout_ms >= 0 && (uint64_t)timeout_ms - elapsed < delay)
            delay = (uint32_t)((uint64_t)timeout_ms - elapsed);
        sched_sleep(delay);
#ifndef LINUX_SOCKET_HOST_TEST
        __asm__ volatile("sti; hlt; cli" ::: "memory");
#endif
    }
}

static int64_t socket_select(linux_ctx_t* ctx, uint64_t count, uint64_t read_arg,
                             uint64_t write_arg, uint64_t except_arg,
                             uint64_t timeout_arg, int nanoseconds) {
    if (count > LINUX_FD_MAX) return -22;
    uint64_t* sets[3] = {(uint64_t*)(uintptr_t)read_arg, (uint64_t*)(uintptr_t)write_arg,
                         (uint64_t*)(uintptr_t)except_arg};
    uint64_t wanted[3]={0,0,0}, result[3]={0,0,0};
    // The current descriptor limit is 64; the x86-64 kernel fd_set copy unit is 8 bytes.
    for (int i=0;i<3;i++) if (count && sets[i]) {
        if (!uaccess_ok(sets[i], 8) || !uaccess_write_ok(sets[i], 8)) return -14;
        wanted[i] = *sets[i];
    }
    int64_t timeout=-1;
    int64_t* ts=(int64_t*)(uintptr_t)timeout_arg;
    if (ts) {
        if (!uaccess_ok(ts, 16) || !uaccess_write_ok(ts,16)) return -14;
        int64_t unit=nanoseconds ? 1000000000 : 1000000;
        if (ts[0]<0 || ts[1]<0 || ts[1]>=unit) return -22;
        int64_t divisor=unit/1000;
        timeout = (uint64_t)ts[0] > (0x7fffffffffffffffull-1000)/1000 ?
                  0x7fffffffffffffffll : ts[0]*1000+(ts[1]+divisor-1)/divisor;
    }
    linux_pollfd_t fds[LINUX_FD_MAX];
    uint64_t used=0;
    for (uint64_t fd=0;fd<count;fd++) {
        uint64_t bit=1ull<<fd;
        int events=(wanted[0]&bit ? 1:0) | (wanted[1]&bit ? 4:0) | (wanted[2]&bit ? 2:0);
        if (!events) continue;
        if (!ctx || ctx->fds[fd]==LINUX_FD_NONE) return -9;
        fds[used].fd=(int32_t)fd; fds[used].events=(int16_t)events; fds[used].revents=0; used++;
    }
    uint32_t began=get_ticks();
    int rc=socket_poll_wait(ctx,fds,used,timeout,1);
    if (rc<0) return rc;
    int ready=0;
    for (uint64_t i=0;i<used;i++) {
        int bits=fds[i].revents;
        if (bits & 0x20) return -9;
        uint64_t bit=1ull<<fds[i].fd;
        if ((wanted[0]&bit) && (bits & (1|8|16))) { result[0]|=bit; ready++; }
        if ((wanted[1]&bit) && (bits & (4|8))) { result[1]|=bit; ready++; }
        if ((wanted[2]&bit) && (bits & 2)) { result[2]|=bit; ready++; }
    }
    for (int i=0;i<3;i++) if (count && sets[i]) *sets[i]=result[i];
    if (ts) {
        uint64_t elapsed=(uint32_t)(get_ticks()-began);
        int64_t remaining=elapsed>=(uint64_t)timeout ? 0 : timeout-(int64_t)elapsed;
        ts[0]=remaining/1000;
        ts[1]=(remaining%1000)*(nanoseconds ? 1000000 : 1000);
    }
    return ready;
}

// 该 syscall 号是否由本模块处理
int linux_socket_handled(uint64_t num) {
    switch (num) {
        case 41: case 42: case 43: case 44: case 45:   // socket connect accept sendto recvfrom
        case 46: case 47: case 48: case 49: case 50:   // sendmsg recvmsg shutdown bind listen
        case 51: case 52: case 53: case 54: case 55:   // getsockname getpeername socketpair setsockopt getsockopt
        case 288: case 291: case 232: case 233: case 281: // accept4 epoll_create1 epoll_wait epoll_ctl epoll_pwait
        case 7: case 271:                               // poll ppoll
        case 23: case 270:                              // select pselect6
            return 1;
        default:
            return 0;
    }
}

// ---- fd 操作 (供 linux.c case 0/1/3 调用) ----

int linux_socket_read(int v, void* buf, int len) {
    if (LINUX_FD_IS_EPOLL(v)) return -9;
    if (LINUX_FD_IS_UNIX(v)) return linux_unix_read(v, buf, len);
    if (!LINUX_FD_IS_SOCKET(v)) return -9;
    linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
    if (!s) return -9;
    if (!s->conn) return -107;
    if (len < 0) return -22;
    if (!len) return 0;
    // P0B.5/P0B.6: 句柄代次/有效性校验 — 断网或槽复用后旧句柄不得误读新连接,
    //               并向 epoll 投递 EPOLLERR|EPOLLHUP, 让等待者立即醒来。
    if (!net_tcp_valid(s->conn) || net_tcp_generation(s->conn) != s->conn_gen) {
        linux_epoll_notify_ready(v, EPOLLERR | EPOLLHUP);
        return -107;                                   // -ENOTCONN
    }
    net_poll();
    int ready = linux_socket_poll(v, 0x05);
    if (ready & 0x08) return s->error ? -s->error : -107;
    if (!s->connected && !(ready & 0x08)) return -11;
    int rc=net_tcp_recv(s->conn, buf, len, s->nonblock ? 0 : 5000);
    return rc < 0 ? (s->nonblock ? -11 : -110) : rc;
}

int linux_socket_write(int v, const void* data, int len) {
    if (LINUX_FD_IS_EPOLL(v)) return -9;
    if (LINUX_FD_IS_UNIX(v)) return linux_unix_write(v, data, len);
    if (!LINUX_FD_IS_SOCKET(v)) return -9;
    linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
    if (!s) return -9;
    if (!s->conn) return -107;
    if (len < 0) return -22;
    if (!len) return 0;
    // P0B.5/P0B.6: 同上, 旧句柄不得误写新连接, 并投递失效事件。
    if (!net_tcp_valid(s->conn) || net_tcp_generation(s->conn) != s->conn_gen) {
        linux_epoll_notify_ready(v, EPOLLERR | EPOLLHUP);
        return -107;                                   // -ENOTCONN
    }
    net_poll();
    int ready = linux_socket_poll(v, 0x04);
    if (!(ready & 0x04)) return (ready & 0x18) ? -32 : -11;
    int rc=net_tcp_send(s->conn, data, len);
    return rc < 0 ? -5 : rc;
}

void linux_socket_close(int v) {
    if (LINUX_FD_IS_EPOLL(v)) { linux_epoll_close(LINUX_EPOLL_IDX(v)); return; }
    if (LINUX_FD_IS_UNIX(v)) { linux_unix_close(v); return; }
    if (!LINUX_FD_IS_SOCKET(v)) return;
    int idx = LINUX_SOCKET_IDX(v);
    linux_socket_t* s = sock_get(idx);
    if (!s) return;
    if (s->conn) net_tcp_close(s->conn);
    s->conn = 0;
    s->conn_gen = 0;
    s->connected = 0;
    s->in_use = 0;
}

// ---- syscall 桥接 ----

uint64_t linux_socket_begin(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                            uint64_t a4, uint64_t a5, uint64_t a6) {
    (void)a4; (void)a5; (void)a6;
    linux_ctx_t* ctx = linux_ctx_current();

    switch (num) {
        case 41: { // socket(domain, type, protocol)
            int domain = (int)a1, type = (int)a2;
            if (type & ~(0xf | 0x800 | 0x80000)) return (uint64_t)-22;
            if ((type & 0xf) != 1 && (type & 0xf) != 2) return (uint64_t)-94;
            if (domain == 1) { // AF_UNIX
                if ((type & 0xf) != 1 || a3 != 0) return (uint64_t)-95;
                if (!ctx) return (uint64_t)-9;
                int v = linux_unix_alloc_endpoint();
                if (v == 0) return (uint64_t)-24;
                int fd = ctx_fd_alloc(ctx);
                if (fd < 0) { linux_unix_close(v); return (uint64_t)-24; }
                ctx->fds[fd] = v;
                ctx->fd_flags[fd] = (type & 0x80000) ? 1 : 0;
                ctx->fd_status[fd] = 0;
                return (uint64_t)fd;
            }
            if (domain != 2 && domain != 10) return (uint64_t)-97;   // -EAFNOSUPPORT
            if (a3 && a3 != ((type & 0xf) == 1 ? 6u : 17u)) return (uint64_t)-93;
            if (!ctx) return (uint64_t)-9;
            int idx = sock_alloc();
            if (idx < 0) return (uint64_t)-24;                        // -EMFILE
            g_sockets[idx].domain = domain;
            g_sockets[idx].type = (type & 0xf);
            g_sockets[idx].nonblock = (type & 0x800) != 0;
            /* P1.1: 记录协议身份（未知类型保持 0 = 未治理） */
            if ((type & 0xf) == 1) g_sockets[idx].proto = 1;       // SOCK_STREAM -> TCP
            else if ((type & 0xf) == 2) g_sockets[idx].proto = 2;  // SOCK_DGRAM  -> UDP
            else g_sockets[idx].proto = 0;
            int fd = ctx_fd_alloc(ctx);
            if (fd < 0) { g_sockets[idx].in_use = 0; return (uint64_t)-24; }
            ctx->fds[fd] = -(LINUX_FD_SOCKET_BASE + idx);
            ctx->fd_flags[fd] = (type & 0x80000) ? 1 : 0;
            ctx->fd_status[fd] = 0;
            return (uint64_t)fd;
        }
        case 42: { // connect(fd, sockaddr* addr, socklen_t addrlen)
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (LINUX_FD_IS_UNIX(v)) {
                if (a3 < 3 || a3 > 110) return (uint64_t)-22;
                const uint8_t* addr = (const uint8_t*)(uintptr_t)a2;
                if (!addr || !uaccess_ok(addr, (unsigned long)a3)) return (uint64_t)-14;
                if (addr[0] != 1 || addr[1] != 0) return (uint64_t)-97;
                if (!addr[2]) return (uint64_t)-95; // abstract namespace not implemented
                char path[109];
                uint64_t n = 0;
                while (n < a3 - 2 && addr[2+n]) { path[n] = (char)addr[2+n]; n++; }
                path[n] = 0;
                return (uint64_t)linux_unix_connect(v, path);
            }
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (!s) return (uint64_t)-9;
            if (s->domain != 2) return (uint64_t)-97; // IPv6 data plane is not implemented.
            if (s->type != 1) return (uint64_t)-95;  // UDP must never silently use TCP.
            if (s->conn) {
                linux_socket_poll(v, 0x04);
                return (uint64_t)(int64_t)(s->connected ? -106 : -114);
            }
            // sockaddr_in: family(2) + port(2, 网络字节序) + ip(4)
            uint8_t* addr = (uint8_t*)(uintptr_t)a2;
            if (a3 < 16) return (uint64_t)-22;
            if (!addr || !uaccess_ok(addr, 16)) return (uint64_t)-14;
            if (addr[0] != 2 || addr[1] != 0) return (uint64_t)-97;
            uint16_t port = ((uint16_t)addr[2] << 8) | addr[3];
            uint8_t ip[4] = {addr[4], addr[5], addr[6], addr[7]};
            void* conn = 0;
            int rc = s->nonblock ? net_tcp_connect_start(ip, port, &conn) :
                                  net_tcp_connect(ip, port, &conn, 5000);
            if (rc != 0) {
                if (rc == -1) return (uint64_t)-110;                  // -ETIMEDOUT
                return (uint64_t)-101;                                // -ENETUNREACH
            }
            s->conn = conn;
            s->conn_gen = net_tcp_generation(conn);   // P0B.5: 记录分配时代次
            s->connected = !s->nonblock;
            s->error = 0;
            s->error_latched = 0;
            s->peer_ip[0] = ip[0]; s->peer_ip[1] = ip[1];
            s->peer_ip[2] = ip[2]; s->peer_ip[3] = ip[3];
            s->peer_port = port;
            return s->nonblock ? (uint64_t)-115 : 0; // EINPROGRESS
        }
        case 44: { // sendto(fd, buf, len, flags, dest_addr, addrlen)
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            const void* buf = (const void*)(uintptr_t)a2;
            int len = (int)a3;
            if (len < 0) return (uint64_t)-22;
            if (len && !uaccess_ok(buf, (unsigned long)len)) return (uint64_t)-14;
            int rc = linux_socket_write(v, buf, len);
            if (rc < 0) return (uint64_t)(int64_t)rc;
            return (uint64_t)rc;
        }
        case 45: { // recvfrom(fd, buf, len, flags, src_addr, addrlen)
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            void* buf = (void*)(uintptr_t)a2;
            int len = (int)a3;
            if (len < 0) return (uint64_t)-22;
            if (len && !uaccess_write_ok(buf, (unsigned long)len)) return (uint64_t)-14;
            int rc = linux_socket_read(v, buf, len);
            if (rc < 0) return (uint64_t)(int64_t)rc;
            return (uint64_t)rc;
        }
        case 48: { // shutdown(fd, how)
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (s && s->conn) { net_tcp_close(s->conn); s->conn = 0; s->conn_gen = 0; s->connected = 0; }
            return 0;
        }
        case 49: {  // bind(fd, addr, addrlen) — P1.3 完整治理
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (!s) return (uint64_t)-9;
            const uint8_t* addr = (const uint8_t*)(uintptr_t)a2;
            int addrlen = (int)a3;
            if (!addr) return (uint64_t)-22;
            if (addrlen < 8 || !uaccess_ok(addr, 8)) return (uint64_t)-14;
            if (addr[0] != 2) return (uint64_t)-97;                 // EAFNOSUPPORT
            int port = ((int)addr[2] << 8) | addr[3];               // 与 :165 同一规则
            uint8_t ip[4] = {addr[4], addr[5], addr[6], addr[7]};
            int proto = s->proto;
            if (proto == 0) return (uint64_t)-95;                   // EOPNOTSUPP: 未治理类型
            port_principal_t caller;
            caller.kind = PORT_PRINCIPAL_PROCESS;
            caller.sid = 0; caller.pid = ctx->pid; caller.session = 0;
            uint32_t flags = s->reuseaddr ? 0x1u : 0u;
            int grant = 0;
            int rc = port_net_bind_check(proto, addr[0], ip, port, &caller, flags, &grant);
            if (rc < 0) return (uint64_t)rc;
            rc = port_net_bind_commit(proto, addr[0], ip, port, &caller, flags, grant);
            if (rc < 0) return (uint64_t)rc;
            s->local_port = port;
            s->local_addr[0] = ip[0]; s->local_addr[1] = ip[1];
            s->local_addr[2] = ip[2]; s->local_addr[3] = ip[3];
            s->wildcard = (uint8_t)((ip[0] | ip[1] | ip[2] | ip[3]) ? 0 : 1);
            s->bound = 1;
            return 0;
        }
        case 50: {  // listen(fd, backlog) — P1.3 完整治理
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (!s || !s->bound) return (uint64_t)-22;              // 未 bind -> EINVAL
            if (s->listening) return (uint64_t)-22;                 // 重复 listen -> EINVAL
            int rc = port_net_listen(s->proto, ctx->pid, s->local_port, (int)a2);
            if (rc < 0) return (uint64_t)rc;
            s->listening = 1;
            int bl = (int)a2;
            if (bl > 8) bl = 8;
            if (bl < 0) bl = 0;
            s->backlog = (uint8_t)bl;
            return 0;                                               // 不建 SYN 队列; accept 保持 -EAGAIN
        }
        case 43: case 288: return (uint64_t)-11;   // accept/accept4 — 数据面由 S7.1 FR-NET-01 补齐
        case 46: { // sendmsg(fd, msg, flags)
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (LINUX_FD_IS_EPOLL(v)) return (uint64_t)-9;
            if (LINUX_FD_IS_UNIX(v)) {
                const uint8_t* msg = (const uint8_t*)(uintptr_t)a2;
                if (!msg || !uaccess_ok(msg, 56)) return (uint64_t)-14;
                const void* iov_base = *(const void**)(uintptr_t)(msg + 16);
                int iov_len = (int)*(const uint64_t*)(uintptr_t)(msg + 24);
                if (iov_len < 0) iov_len = 0;
                if (iov_len && !uaccess_ok(iov_base, (unsigned long)iov_len)) return (uint64_t)-14;
                int rc = linux_unix_sendmsg(v, iov_base, iov_len, 0, 0, (int)a3);
                if (rc < 0) return (uint64_t)(int64_t)rc;
                return (uint64_t)rc;
            }
            return (uint64_t)-38;
        }
        case 47: { // recvmsg(fd, msg, flags)
            if (!ctx) return (uint64_t)-9;
            int fd = (int)a1;
            if (fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (LINUX_FD_IS_EPOLL(v)) return (uint64_t)-9;
            if (LINUX_FD_IS_UNIX(v)) {
                uint8_t* msg = (uint8_t*)(uintptr_t)a2;
                if (!msg || !uaccess_ok(msg, 56)) return (uint64_t)-14;
                void* iov_base = *(void**)(uintptr_t)(msg + 16);
                int iov_len = (int)*(uint64_t*)(uintptr_t)(msg + 24);
                if (iov_len < 0) iov_len = 0;
                if (iov_len && !uaccess_ok(iov_base, (unsigned long)iov_len)) return (uint64_t)-14;
                int rc = linux_unix_recvmsg(v, iov_base, iov_len, 0, 0, (int)a3);
                if (rc < 0) return (uint64_t)(int64_t)rc;
                return (uint64_t)rc;
            }
            return (uint64_t)-38;
        }
        case 51: // getsockname
        case 52: { // getpeername
            int fd = (int)a1;
            if (!ctx || fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (!s) return (uint64_t)-9;
            if (s->domain != 2) return (uint64_t)-97;
            if (num == 52) {
                linux_socket_poll(v, 0x04);
                if (!s->connected || !s->conn) return (uint64_t)-107;
            }
            uint8_t addr[16] = {2, 0}; // AF_INET is host endian; port/address are network endian.
            uint16_t port = 0;
            if (num == 52) {
                port = s->peer_port;
                for (int i=0;i<4;i++) addr[4+i] = s->peer_ip[i];
            } else if (s->conn) {
                if (net_tcp_local_address(s->conn, addr + 4, &port) < 0) return (uint64_t)-107;
            } else if (s->bound) {
                port = (uint16_t)s->local_port;
                for (int i=0;i<4;i++) addr[4+i] = s->local_addr[i];
            }
            addr[2] = (uint8_t)(port >> 8); addr[3] = (uint8_t)port;
            return (uint64_t)(int64_t)socket_copy_result(a2, a3, addr, 16, 1);
        }
        case 53: { // socketpair(domain, type, proto, fds[2])
            int domain = (int)a1;
            if (domain != 1) return (uint64_t)-97;
            if ((a2 & 0xf) != 1 || a3 != 0) return (uint64_t)-95;
            if (a2 & ~(uint64_t)(0xf | 0x800 | 0x80000)) return (uint64_t)-22;
            if (!ctx) return (uint64_t)-9;
            int* fds = (int*)(uintptr_t)a4;
            if (!fds || !uaccess_write_ok(fds, 8)) return (uint64_t)-14;
            int raw_fds[2];
            int rc = linux_unix_socketpair(raw_fds);
            if (rc < 0) return (uint64_t)rc;
            int fd0 = ctx_fd_alloc(ctx);
            if (fd0 < 0) { linux_unix_close(raw_fds[0]); linux_unix_close(raw_fds[1]); return (uint64_t)-24; }
            ctx->fds[fd0] = raw_fds[0]; // reserve before looking for the second fd
            int fd1 = ctx_fd_alloc(ctx);
            if (fd1 < 0) { linux_unix_close(raw_fds[0]); linux_unix_close(raw_fds[1]); ctx->fds[fd0] = LINUX_FD_NONE; return (uint64_t)-24; }
            ctx->fds[fd1] = raw_fds[1];
            ctx->fd_flags[fd0] = ctx->fd_flags[fd1] = (a2 & 0x80000) ? 1 : 0;
            ctx->fd_status[fd0] = ctx->fd_status[fd1] = 0;
            fds[0] = fd0;
            fds[1] = fd1;
            return 0;
        }
        case 54: { // setsockopt: accepted options must take the supplied value.
            int fd = (int)a1;
            if (!ctx || fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (!s) return (uint64_t)-9;
            int level = (int)a2, optname = (int)a3;
            if (!((level == 1 && (optname == 2 || optname == 15)) ||
                  (level == 6 && optname == 1))) return (uint64_t)-92;
            if (a5 < sizeof(int32_t)) return (uint64_t)-22;
            const int32_t* value = (const int32_t*)(uintptr_t)a4;
            if (!value || !uaccess_ok(value, sizeof(*value))) return (uint64_t)-14;
            if (level == 6) s->nodelay = *value != 0;
            else if (optname == 2) s->reuseaddr = *value != 0;
            else s->reuseport = *value != 0;
            return 0;
        }
        case 55: { // getsockopt: SO_ERROR is required after an asynchronous connect.
            int fd = (int)a1;
            if (!ctx || fd < 0 || fd >= LINUX_FD_MAX) return (uint64_t)-9;
            int v = ctx->fds[fd];
            if (!LINUX_FD_IS_SOCKET(v)) return (uint64_t)-9;
            linux_socket_t* s = sock_get(LINUX_SOCKET_IDX(v));
            if (!s) return (uint64_t)-9;
            int level = (int)a2, optname = (int)a3;
            int32_t value;
            if (level == 1) {
                switch (optname) {
                    case 2: value = s->reuseaddr; break;
                    case 3: value = s->type; break; // SO_TYPE
                    case 4: linux_socket_poll(v, 0); value = s->error; break;
                    case 15: value = s->reuseport; break;
                    case 38: value = s->type == 1 ? 6 : 17; break; // SO_PROTOCOL
                    case 39: value = s->domain; break; // SO_DOMAIN
                    default: return (uint64_t)-92;
                }
            } else if (level == 6 && optname == 1) value = s->nodelay;
            else return (uint64_t)-92;
            int rc = socket_copy_result(a4, a5, &value, sizeof(value), 0);
            if (!rc && level == 1 && optname == 4) s->error = 0;
            return (uint64_t)(int64_t)rc;
        }
        case 291: { // epoll_create1(flags)
            if (!ctx) return (uint64_t)-9;
            int epfd = linux_epoll_create1((int)a1);
            if (epfd < 0) return (uint64_t)epfd;
            int fd = ctx_fd_alloc(ctx);
            if (fd < 0) { linux_epoll_close(epfd); return (uint64_t)-24; }
            ctx->fds[fd] = -(LINUX_FD_EPOLL_BASE + epfd);
            ctx->fd_flags[fd] = (a1 & 0x80000) ? 1 : 0;
            ctx->fd_status[fd] = 0;
            return (uint64_t)fd;
        }
        case 233: { // epoll_ctl(epfd, op, fd, event)
            if (!ctx) return (uint64_t)-9;
            int efd = (int)a1, op = (int)a2, target_fd = (int)a3;
            if (efd < 0 || efd >= LINUX_FD_MAX) return (uint64_t)-9;
            int ev = ctx->fds[efd];
            if (!LINUX_FD_IS_EPOLL(ev)) return (uint64_t)-9;
            if (target_fd < 0 || target_fd >= LINUX_FD_MAX ||
                ctx->fds[target_fd] == LINUX_FD_NONE) return (uint64_t)-9;
            if (efd == target_fd) return (uint64_t)-22;
            if (op != EPOLL_CTL_ADD && op != EPOLL_CTL_MOD && op != EPOLL_CTL_DEL)
                return (uint64_t)-22;
            int target_v = ctx->fds[target_fd];
            epoll_event_t evbuf;
            epoll_event_t* evp = 0;
            if (op != EPOLL_CTL_DEL) {
                if (!a4 || !uaccess_ok((const void*)(uintptr_t)a4, sizeof(epoll_event_t)))
                    return (uint64_t)-14;
                evbuf = *(const epoll_event_t*)(uintptr_t)a4;
                evp = &evbuf;
            }
            return (uint64_t)linux_epoll_ctl(LINUX_EPOLL_IDX(ev), op, target_v, evp);
        }
        case 232: // epoll_wait(epfd, events, maxevents, timeout)
        case 281: { // epoll_pwait adds sigmask and sigsetsize in a5/a6
            if (!ctx) return (uint64_t)-9;
            int efd = (int)a1;
            if (efd < 0 || efd >= LINUX_FD_MAX) return (uint64_t)-9;
            int ev = ctx->fds[efd];
            if (!LINUX_FD_IS_EPOLL(ev)) return (uint64_t)-9;
            if (num == 281 && a5) {
                if (a6 != sizeof(uint64_t)) return (uint64_t)-22;
                if (!uaccess_ok((const void*)(uintptr_t)a5, sizeof(uint64_t)))
                    return (uint64_t)-14;
                // Signal masking is not implemented. Never silently ignore a
                // requested atomic mask change; a NULL mask remains supported.
                return (uint64_t)-95; // -EOPNOTSUPP
            }
            epoll_event_t* out = (epoll_event_t*)(uintptr_t)a2;
            int maxevents = (int)a3;
            if (maxevents <= 0 || (uint64_t)maxevents > 0x7fffffffu / sizeof(epoll_event_t))
                return (uint64_t)-22;
            if (!out ||
                !uaccess_write_ok(out, (unsigned long)maxevents * sizeof(epoll_event_t)))
                return (uint64_t)-14;
            return (uint64_t)linux_epoll_wait(LINUX_EPOLL_IDX(ev), out, maxevents, (int)a4);
        }
        case 7:
            return (uint64_t)(int64_t)socket_poll_wait(ctx, (linux_pollfd_t*)(uintptr_t)a1,
                                                      a2, (int32_t)a3, 0);
        case 271: { // ppoll: timespec is relative; NULL means infinite.
            int64_t timeout = -1;
            if (a3) {
                const int64_t* ts = (const int64_t*)(uintptr_t)a3;
                if (!uaccess_ok(ts, 2 * sizeof(*ts))) return (uint64_t)-14;
                if (ts[0] < 0 || ts[1] < 0 || ts[1] >= 1000000000) return (uint64_t)-22;
                if ((uint64_t)ts[0] > (0x7fffffffffffffffull - 1000) / 1000)
                    timeout = 0x7fffffffffffffffll;
                else timeout = ts[0] * 1000 + (ts[1] + 999999) / 1000000;
            }
            if (a4) {
                if (a5 != sizeof(uint64_t)) return (uint64_t)-22;
                if (!uaccess_ok((const void*)(uintptr_t)a4, sizeof(uint64_t))) return (uint64_t)-14;
                return (uint64_t)-95; // atomic signal-mask replacement is not implemented
            }
            return (uint64_t)(int64_t)socket_poll_wait(ctx, (linux_pollfd_t*)(uintptr_t)a1, a2, timeout, 0);
        }
        case 23:
            return (uint64_t)socket_select(ctx,a1,a2,a3,a4,a5,0);
        case 270: {
            if (a6) {
                const uint64_t* mask_args=(const uint64_t*)(uintptr_t)a6;
                if (!uaccess_ok(mask_args,16)) return (uint64_t)-14;
                if (mask_args[0]) {
                    if (mask_args[1]!=8) return (uint64_t)-22;
                    if (!uaccess_ok((const void*)(uintptr_t)mask_args[0],8)) return (uint64_t)-14;
                    return (uint64_t)-95;
                }
            }
            return (uint64_t)socket_select(ctx,a1,a2,a3,a4,a5,1);
        }
        default: return (uint64_t)-38;             // -ENOSYS
    }
}

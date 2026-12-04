// linux_unix.h - AF_UNIX Unix domain socket (B1-T2)
//
// Chrome 经 socket(AF_UNIX) 连接 FSOS 内置 X11 服务器 (/tmp/.X11-unix/X0)。
// 本模块提供 Unix domain socket 的字节流双向通道 (socketpair) 与独立端点。
// fd 编码: v = -(LINUX_FD_UNIX_BASE + endpoint_idx), 与 TCP socket (2000+) 不冲突。
#ifndef LINUX_UNIX_H
#define LINUX_UNIX_H

#include <stdint.h>

// AF_UNIX fd 编码
#define LINUX_FD_UNIX_BASE       3000
#define LINUX_FD_IS_UNIX(v)      ((v) <= -LINUX_FD_UNIX_BASE && (v) > -(LINUX_FD_UNIX_BASE + LINUX_UNIX_MAX_ENDPOINTS))
#define LINUX_UNIX_IDX(v)        ((-(v) - LINUX_FD_UNIX_BASE))

#define LINUX_UNIX_MAX_ENDPOINTS  32
#define LINUX_UNIX_MAX_PAIRS      16
#define LINUX_UNIX_BUF_SIZE       8192

// 创建双向 Unix socket 对, out_fds[0]/out_fds[1] 填入编码值
// 返回 0 成功, -24 (-EMFILE) 失败
int linux_unix_socketpair(int out_fds[2]);

// 分配一个独立 AF_UNIX endpoint (socket(AF_UNIX) 用)
// 返回编码值 (负数), 0 失败
int linux_unix_alloc_endpoint(void);

// 字节流读写: v = 编码值
// read: >0 字节 / 0 对端关闭(EOF) / -11 EAGAIN(无数据) / -9 EBADF / -32 EPIPE
// write: >0 字节 / -11 EAGAIN(缓冲满) / -9 EBADF / -32 EPIPE
int  linux_unix_read(int v, void* buf, int len);
int  linux_unix_write(int v, const void* data, int len);
void linux_unix_close(int v);

// 路径绑定 (connect 用): 识别 /tmp/.X11-unix/X0 连接到 X11 服务器
// 返回 0 成功, -2 (-ENOENT) 路径不识别
int linux_unix_connect(int v, const char* path);

// 查询 endpoint 是否已 connect
int linux_unix_is_connected(int v);

// sendmsg/recvmsg 带 fd 传递 (SCM_RIGHTS)
// sendmsg: >0 字节 / -32 EPIPE(对端关闭) / -9 EBADF
// recvmsg: >0 字节 / 0 EOF / -32 EPIPE / -9 EBADF
#define LINUX_UNIX_MAX_FDS  16

int linux_unix_sendmsg(int v, const void* data, int len,
                       const int* fds, int fd_count, int flags);
int linux_unix_recvmsg(int v, void* buf, int len,
                       int* out_fds, int* out_fd_count, int flags);

// 重置全部 (测试用)
void linux_unix_reset(void);

// ---- T2.4: 服务端端点与可读查询 ----

// 返回可读字节数 (>=0), 用于 epoll 判定是否可读; 非法返回 -9
int linux_unix_pending(int v);
// Non-consuming Linux poll event mask (including peer EOF and write capacity).
int linux_unix_poll(int v, int events);

// 分配一个服务端端点 (持有 A 端, 供 X11 服务器接受连接)
// 返回编码值 (负数), 0 失败
int linux_unix_alloc_server_endpoint(void);

// 对端是否可连接 (socketpair 对端未关闭 / 独立端点已 connect), 1=是
int linux_unix_peer_connected(int v);

// socketpair 两端是否均可互读, 1=是
int linux_unix_socketpair_connected(int pair[2]);

#endif // LINUX_UNIX_H

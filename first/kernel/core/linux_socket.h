// linux_socket.h - socket 系统调用桥接层 (P3)
//
// 将 Linux socket 系列 syscall (socket/bind/connect/sendto/recvfrom/...)
// 桥接到 FSOS net.c 的 TCP/UDP 协议栈, 为 Chrome 网络子进程提供流式连接。
// linux.c 的 default 分支在返回 -ENOSYS 前先询问本模块 (linux_socket_handled)。
#ifndef LINUX_SOCKET_H
#define LINUX_SOCKET_H

#include <stdint.h>
#include "linux_unix.h"
#include "linux_epoll.h"

// socket fd 编码: ctx->fds[fd] = -(LINUX_FD_SOCKET_BASE + idx)
// idx 为 g_sockets[] 下标; 与管道 fd 编码 (LINUX_FD_PIPE_BASE=1000) 不冲突
#define LINUX_FD_SOCKET_BASE   2000
#define LINUX_SOCKET_MAX       16
#define LINUX_FD_IS_SOCKET(v)  ((v) <= -LINUX_FD_SOCKET_BASE && (v) > -(LINUX_FD_SOCKET_BASE + LINUX_SOCKET_MAX))
#define LINUX_SOCKET_IDX(v)    ((-(v) - LINUX_FD_SOCKET_BASE))
#define LINUX_FD_IS_SOCKETLIKE(v) (LINUX_FD_IS_SOCKET(v) || LINUX_FD_IS_UNIX(v) || LINUX_FD_IS_EPOLL(v))

// syscall 桥接: linux.c default 分支在返回 -ENOSYS 前先询问本模块
// 返回 1 表示该 syscall 号由本模块处理, 0 表示不处理
int      linux_socket_handled(uint64_t num);

// 执行 socket 系列 syscall; 返回值同 Linux syscall 语义 (成功返回 fd/字节数, 失败返回负 errno)
uint64_t linux_socket_begin(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3,
                            uint64_t a4, uint64_t a5, uint64_t a6);

// fd 操作: 供 linux.c case 0(read)/1(write)/3(close) 对 socket fd 调用
// v = ctx->fds[fd] (socket fd 编码值, 不是 fd 编号)
int  linux_socket_read(int v, void* buf, int len);          // >0 字节 / 0 对端关闭 / 负 Linux errno
int  linux_socket_write(int v, const void* data, int len);  // >=0 字节 / 负 Linux errno
void linux_socket_close(int v);
int  linux_socket_poll(int v, int events);
int  linux_socket_fcntl(int v, int cmd, uint64_t arg);

#endif // LINUX_SOCKET_H

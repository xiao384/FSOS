// linux_epoll.h - epoll 事件通知 (B2-T2)
//
// Chrome 大量使用 epoll 事件循环。本模块提供真实 epoll 语义
// (interest list + ready queue), 替代既有桩化返回 0。
#ifndef LINUX_EPOLL_H
#define LINUX_EPOLL_H

#include <stdint.h>

#define LINUX_EPOLL_MAX_INSTANCES  16
#define LINUX_EPOLL_MAX_INTERESTS  64
#define LINUX_EPOLL_MAX_READY      64

// epoll fd 编码: v = -(LINUX_FD_EPOLL_BASE + epfd)
#define LINUX_FD_EPOLL_BASE    4000
#define LINUX_FD_IS_EPOLL(v)   ((v) <= -LINUX_FD_EPOLL_BASE && (v) > -(LINUX_FD_EPOLL_BASE + LINUX_EPOLL_MAX_INSTANCES))
#define LINUX_EPOLL_IDX(v)     ((-(v) - LINUX_FD_EPOLL_BASE))

// epoll events 标志
#define EPOLLIN       0x001u
#define EPOLLOUT      0x004u
#define EPOLLERR      0x008u
#define EPOLLHUP      0x010u
#define EPOLLRDHUP    0x2000u
#define EPOLLONESHOT  0x40000000u
#define EPOLLET       0x80000000u

// epoll_ctl op
#define EPOLL_CTL_ADD  1
#define EPOLL_CTL_DEL  2
#define EPOLL_CTL_MOD  3

// epoll_event 结构 (Linux ABI: events(4) + data(8))
typedef struct __attribute__((packed)) {
    uint32_t events;
    uint64_t data;
} epoll_event_t;

// 创建 epoll 实例, 返回 epfd (>=0), -9 (-EBADF) 失败
int linux_epoll_create1(int flags);

// 添加/修改/删除 interest
int linux_epoll_ctl(int epfd, int op, int fd, const epoll_event_t* event);

// 等待就绪事件, 返回就绪事件数
int linux_epoll_wait(int epfd, epoll_event_t* events, int maxevents, int timeout_ms);

// 将 fd 标记为就绪 (供 linux_socket/linux_unix 调用)
void linux_epoll_notify_ready(int fd, uint32_t events);

// 关闭 epoll 实例
void linux_epoll_close(int epfd);

// 重置 (测试用)
void linux_epoll_reset(void);

#endif // LINUX_EPOLL_H

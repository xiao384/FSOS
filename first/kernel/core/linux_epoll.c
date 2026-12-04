// linux_epoll.c - epoll 事件通知实现 (B2-T2)
//
// 维护 epoll 实例表 g_epolls[], 每个实例含 interest list 和 ready queue。
// linux_socket/linux_unix 收发数据时调 linux_epoll_notify_ready 标记就绪。
#include "linux_epoll.h"
#include "sched.h"      // T5.1: 空队列时让出 CPU (消除忙等)
#include "syslog.h"
#include <stddef.h>
#include <string.h>

typedef struct {
    int      in_use;
    int      fd;
    uint32_t events;
    uint64_t data;
} epoll_interest_t;

typedef struct {
    int      in_use;
    epoll_interest_t interests[LINUX_EPOLL_MAX_INTERESTS];
    int      interest_count;
    epoll_event_t ready[LINUX_EPOLL_MAX_READY];
    int      ready_count;
    int      ready_head;
} linux_epoll_instance_t;

static linux_epoll_instance_t g_epolls[LINUX_EPOLL_MAX_INSTANCES];

int linux_epoll_create1(int flags) {
    (void)flags;
    for (int i = 0; i < LINUX_EPOLL_MAX_INSTANCES; i++) {
        if (!g_epolls[i].in_use) {
            g_epolls[i].in_use = 1;
            g_epolls[i].interest_count = 0;
            g_epolls[i].ready_count = 0;
            g_epolls[i].ready_head = 0;
            for (int j = 0; j < LINUX_EPOLL_MAX_INTERESTS; j++)
                g_epolls[i].interests[j].in_use = 0;
            return i;
        }
    }
    syslog(SYSLOG_WARN, "[epoll] 实例表已满");
    return -9;
}

int linux_epoll_ctl(int epfd, int op, int fd, const epoll_event_t* event) {
    if (epfd < 0 || epfd >= LINUX_EPOLL_MAX_INSTANCES || !g_epolls[epfd].in_use)
        return -9;
    linux_epoll_instance_t* ep = &g_epolls[epfd];
    int found = -1;
    for (int i = 0; i < LINUX_EPOLL_MAX_INTERESTS; i++) {
        if (ep->interests[i].in_use && ep->interests[i].fd == fd) {
            found = i;
            break;
        }
    }
    switch (op) {
        case EPOLL_CTL_ADD:
            if (found >= 0) return -17;
            for (int i = 0; i < LINUX_EPOLL_MAX_INTERESTS; i++) {
                if (!ep->interests[i].in_use) {
                    ep->interests[i].in_use = 1;
                    ep->interests[i].fd = fd;
                    ep->interests[i].events = event ? event->events : 0;
                    ep->interests[i].data = event ? event->data : 0;
                    ep->interest_count++;
                    return 0;
                }
            }
            return -28;
        case EPOLL_CTL_MOD:
            if (found < 0) return -2;
            ep->interests[found].events = event ? event->events : 0;
            ep->interests[found].data = event ? event->data : 0;
            return 0;
        case EPOLL_CTL_DEL:
            if (found < 0) return -2;
            ep->interests[found].in_use = 0;
            ep->interest_count--;
            return 0;
        default:
            return -22;
    }
}

int linux_epoll_wait(int epfd, epoll_event_t* events, int maxevents, int timeout_ms) {
    if (epfd < 0 || epfd >= LINUX_EPOLL_MAX_INSTANCES || !g_epolls[epfd].in_use)
        return -9;
    if (!events || maxevents <= 0) return -22;
    linux_epoll_instance_t* ep = &g_epolls[epfd];
    int n = 0;
    while (n < maxevents && ep->ready_count > 0) {
        events[n] = ep->ready[ep->ready_head];
        ep->ready_head = (ep->ready_head + 1) % LINUX_EPOLL_MAX_READY;
        ep->ready_count--;
        n++;
    }
    // T5.1: 空队列且非非阻塞(timeout!=0) 时让出 CPU, 消除 100% 忙等。
    // timeout==0 保持非阻塞语义立即返回; 主线程/无调度器时 sched_sleep 内部 no-op。
    if (n == 0 && timeout_ms != 0) {
        int ms = timeout_ms > 0 ? (timeout_ms > 10 ? 10 : timeout_ms) : 1;
        sched_sleep((uint32_t)ms);
    }
    return n;
}

void linux_epoll_notify_ready(int fd, uint32_t events) {
    for (int i = 0; i < LINUX_EPOLL_MAX_INSTANCES; i++) {
        if (!g_epolls[i].in_use) continue;
        linux_epoll_instance_t* ep = &g_epolls[i];
        for (int j = 0; j < LINUX_EPOLL_MAX_INTERESTS; j++) {
            if (ep->interests[j].in_use && ep->interests[j].fd == fd) {
                uint32_t matched = events & ep->interests[j].events;
                if (matched && ep->ready_count < LINUX_EPOLL_MAX_READY) {
                    int idx = (ep->ready_head + ep->ready_count) % LINUX_EPOLL_MAX_READY;
                    ep->ready[idx].events = matched;
                    ep->ready[idx].data = ep->interests[j].data;
                    ep->ready_count++;
                }
                break;
            }
        }
    }
}

void linux_epoll_close(int epfd) {
    if (epfd < 0 || epfd >= LINUX_EPOLL_MAX_INSTANCES) return;
    g_epolls[epfd].in_use = 0;
}

void linux_epoll_reset(void) {
    memset(g_epolls, 0, sizeof(g_epolls));
}
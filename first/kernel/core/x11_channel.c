// x11_channel.c - X11 显示通道泵实现 (chrome_browser_complete T2.5)
#include "x11_channel.h"
#include "linux_unix.h"
#include "x11_server.h"
#include "linux_epoll.h"
#include "syslog.h"
#include <string.h>

static x11_channel_client_t g_chan[X11_CHANNEL_MAX_CLIENTS];

void x11_channel_init(void) {
    x11_channel_reset();
}

void x11_channel_reset(void) {
    memset(g_chan, 0, sizeof(g_chan));
    for (int i = 0; i < X11_CHANNEL_MAX_CLIENTS; i++)
        g_chan[i].server_idx = -1;
    x11_server_reset();
}

int x11_channel_accept(int unix_fd) {
    if (!LINUX_FD_IS_UNIX(unix_fd)) return -9;
    for (int i = 0; i < X11_CHANNEL_MAX_CLIENTS; i++) {
        if (g_chan[i].in_use) continue;
        g_chan[i].in_use = 1;
        g_chan[i].unix_fd = unix_fd;
        g_chan[i].server_idx = i;
        g_chan[i].first_window = 0;
        g_chan[i].req_count = 0;
        g_chan[i].evt_count = 0;
        g_chan[i].pending_len = 0;
        x11_server_on_client_connect(i);
        return i;
    }
    return -24;   // -EMFILE
}

int x11_channel_pump(int client_idx) {
    if (client_idx < 0 || client_idx >= X11_CHANNEL_MAX_CLIENTS) return -9;
    x11_channel_client_t* c = &g_chan[client_idx];
    if (!c->in_use) return -9;

    int rc = 0;
    // ---- 请求方向: socket -> x11_server (read 循环直到 EOF/EAGAIN) ----
    for (;;) {
        uint8_t buf[4096];
        int n = linux_unix_read(c->unix_fd, buf, (int)sizeof(buf));
        if (n == 0) { rc = -1; break; }        // peer EOF
        if (n < 0) break;                      // EAGAIN / 错误
        x11_server_on_data(c->server_idx, buf, n);
        c->req_count++;
    }

    // ---- 事件方向: x11_server -> socket (含背压保留) ----
    if (c->pending_len > 0) {
        int w = linux_unix_write(c->unix_fd, c->pending_evt, c->pending_len);
        if (w == c->pending_len) {
            c->evt_count++; c->pending_len = 0;
        } else if (w > 0) {
            memmove(c->pending_evt, c->pending_evt + w, c->pending_len - w);
            c->pending_len -= w;
        }
    }
    if (c->pending_len == 0) {
        uint8_t evt[X11_CHANNEL_MAX_EVENT_BUF];
        int en = x11_server_poll_event(evt, (int)sizeof(evt));
        if (en > 0) {
            int w = linux_unix_write(c->unix_fd, evt, en);
            if (w == en) {
                c->evt_count++;
            } else {
                int start = (w > 0) ? w : 0;
                int keep = en - start;
                if (keep > X11_CHANNEL_MAX_EVENT_BUF) keep = X11_CHANNEL_MAX_EVENT_BUF;
                memcpy(c->pending_evt, evt + start, keep);
                c->pending_len = keep;    // 保留到下一轮 (背压)
            }
        }
    }

    if (x11_server_first_window_flag(c->server_idx)) c->first_window = 1;
    linux_epoll_notify_ready(c->unix_fd, EPOLLIN);
    return rc;
}

int x11_channel_first_window_seen(int client_idx) {
    if (client_idx < 0 || client_idx >= X11_CHANNEL_MAX_CLIENTS) return 0;
    if (!g_chan[client_idx].in_use) return 0;
    if (g_chan[client_idx].first_window) return 1;
    if (x11_server_first_window_flag(g_chan[client_idx].server_idx)) {
        g_chan[client_idx].first_window = 1;
        return 1;
    }
    return 0;
}

int x11_channel_has_client(void) {
    for (int i = 0; i < X11_CHANNEL_MAX_CLIENTS; i++)
        if (g_chan[i].in_use) return 1;
    return 0;
}

void x11_channel_close(int client_idx) {
    if (client_idx < 0 || client_idx >= X11_CHANNEL_MAX_CLIENTS) return;
    if (!g_chan[client_idx].in_use) return;
    x11_server_cleanup_client(g_chan[client_idx].server_idx);
    linux_unix_close(g_chan[client_idx].unix_fd);
    g_chan[client_idx].in_use = 0;
    g_chan[client_idx].pending_len = 0;
}
// x11_channel.h - X11 显示通道泵 (chrome_browser_complete T2.5)
//
// 把 AF_UNIX 字节流与内置 X11 服务器对接:
//   请求方向: linux_unix_pending/read → x11_server_on_data
//   事件方向: x11_server_poll_event → linux_unix_write
// 半包由 x11_server_on_data 内部按协议长度切分; 写背压时事件保留到下一轮。
#ifndef X11_CHANNEL_H
#define X11_CHANNEL_H

#include <stdint.h>

#define X11_CHANNEL_MAX_CLIENTS   8
#define X11_CHANNEL_MAX_EVENT_BUF 4096

typedef struct {
    int      in_use;
    int      unix_fd;                          // AF_UNIX endpoint 编码值 (负)
    int      server_idx;                       // x11_server 客户端索引
    int      first_window;
    int      req_count;
    int      evt_count;
    uint8_t  pending_evt[X11_CHANNEL_MAX_EVENT_BUF];  // 背压保留的事件
    int      pending_len;
} x11_channel_client_t;

void x11_channel_init(void);
void x11_channel_reset(void);

// 接受一个 AF_UNIX 端点作为 X11 客户端, 返回 client_idx (0..7) / 负错误码
int x11_channel_accept(int unix_fd);

// 泵一轮: socket<->x11_server 双向搬运; 返回 0 / -1(peer EOF) / 负错误码
int x11_channel_pump(int client_idx);

// 该客户端是否已出现首窗
int x11_channel_first_window_seen(int client_idx);

// 是否存在活跃客户端
int x11_channel_has_client(void);

// 关闭客户端 (回收 x11_server 资源与 socket)
void x11_channel_close(int client_idx);

#endif // X11_CHANNEL_H
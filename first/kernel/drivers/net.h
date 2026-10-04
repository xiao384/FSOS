// net.h - 网络设备抽象 + IPv4/ARP/ICMP/UDP/DHCP 协议栈
//
// 分层: 网卡驱动 (net_e1000.c 等) 实现 netdev_t 并注册; net.c 提供协议栈与对外 API。
// 全部采用轮询 (不使用网卡中断), 由 net_poll() 周期性驱动。
#ifndef NET_H
#define NET_H

#include <stdint.h>

#define NET_MAC_LEN 6
#define NET_IP_LEN  4

// ---------------- 网卡抽象 (驱动侧实现) ----------------
typedef struct netdev {
    char     name[16];
    uint8_t  mac[NET_MAC_LEN];
    int      link_up;                            // 1 = 链路 up
    int      present;                            // 1 = 已注册
    int    (*send)(const void* frame, int len);  // 发送以太网帧, 返回 0 成功
    int    (*poll)(void);                        // 取包 (驱动内部调用 net_rx_frame)
} netdev_t;

void      netdev_register(netdev_t* d);   // 驱动 init 中调用
netdev_t* netdev_get(void);               // 无网卡返回 0

// ---------------- 协议栈 ----------------
typedef struct {
    int      nic_present;
    int      enabled;                       // 用户网络开关；与物理链路状态分开
    int      link_up;
    char     nic_name[16];
    uint8_t  mac[NET_MAC_LEN];
    uint8_t  ip[NET_IP_LEN], mask[NET_IP_LEN], gw[NET_IP_LEN], dns[NET_IP_LEN];
    int      dhcp_bound;
    uint32_t rx_packets, tx_packets, arp_entries;
} net_status_t;

int  net_init(void);                       // 绑定已注册网卡并起协议栈 (无网卡返回 -1)
void net_poll(void);                       // 周期驱动: 收包 + DHCP/ARP 超时处理
void net_get_status(net_status_t* st);
int  net_set_enabled(int enabled);          // 关闭立即停止协议收发；开启自动申请 DHCP
void net_set_ip(const uint8_t ip[4], const uint8_t mask[4], const uint8_t gw[4]);
void net_rx_frame(const void* frame, int len);   // 驱动收包后调用

// DHCP (非阻塞)
int  net_dhcp_start(void);
int  net_dhcp_progress(void);              // 0 进行中 / 1 成功 / -1 失败 / 2 未启动

// Ping: 阻塞发送一个 echo 并等待应答, 返回 RTT(ms), -1 超时/失败
int  net_ping(const uint8_t ip[4], int timeout_ms);
// ARP: 查询/解析 (阻塞直到应答或超时), 0 成功
int  net_arp_resolve(const uint8_t ip[4], uint8_t mac_out[NET_MAC_LEN], int timeout_ms);

// 文本输出 (命令行/UI); 返回写入长度
int  net_ifconfig(char* out, int cap);
int  net_arp_dump(char* out, int cap);
const char* net_ip_str(const uint8_t ip[4], char* buf);   // buf 至少 16 字节

// ---- DNS / TCP / HTTP(wget) ----
// 日志回调的颜色码 (与 terminal.c 的 net_log_cb 映射)
#define NET_LOG_DEF  0
#define NET_LOG_OK   1
#define NET_LOG_ERR  2
#define NET_LOG_WARN 3
#define NET_LOG_INFO 4
typedef void (*net_log_fn)(const char* msg, int color);

// DNS: 把主机名解析为 IPv4; 已是点分十进制则直接解析。超时返回 -1。
int  net_dns_resolve(const char* host, uint8_t ip_out[4], int timeout_ms);

// 主动 TCP 连接 (三次握手); 返回 0 成功并把连接存入 *out。
int  net_tcp_connect(const uint8_t dst[4], uint16_t port, void** out, int timeout_ms);
int  net_tcp_send(void* conn, const void* data, int len);          // 返回发送字节数
int  net_tcp_recv(void* conn, void* buf, int cap, int timeout_ms);  // >0 字节 / 0 对端关闭 / -1 超时
void net_tcp_close(void* conn);

// HTTP GET 下载: 解析 URL -> DNS -> TCP -> GET -> 读响应。
// out 写入响应 body (最多 out_cap 字节); *body_offset 置 0; 返回 body 字节数(>=0) 或负错误码。
// 仅支持 HTTP；无网卡、未获得地址、超时或响应不完整时返回错误，不生成模拟内容。
int  net_wget(const char* url, char* out, int out_cap, int* body_offset, net_log_fn log);

#endif // NET_H

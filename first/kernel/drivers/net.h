// net.h - 网络设备抽象 + IPv4/ARP/ICMP/UDP/DHCP 协议栈
//
// 分层: 网卡驱动 (net_e1000.c / 无线驱动 等) 实现 netdev_t 并注册; net.c 提供协议栈与对外 API。
// 全部采用轮询 (不使用网卡中断), 由 net_poll() 周期性驱动。
//
// 有线/无线统一: 协议栈不区分链路介质, 仅通过"当前生效链路"选择发送网卡;
// 有线已连接优先, 其次无线已连接, 均无则未连接 (link_type)。
#ifndef NET_H
#define NET_H

#include <stdint.h>
#include "dns_client.h"   // DNS_MAX_NAMESERVERS 供 net_status_t 多 DNS 服务器数组使用

#define NET_MAC_LEN 6
#define NET_IP_LEN  4

// 生效链路类型 (spec 6.1-4): 0 未连接 / 1 有线 / 2 无线
typedef enum {
    LINK_NONE     = 0,
    LINK_WIRED    = 1,
    LINK_WIRELESS = 2
} link_type_t;

// ---------------- 网卡抽象 (驱动侧实现) ----------------
// 无线能力项为尾部追加的可选回调: 有线驱动保持为空即可 (wireless=0)。
typedef struct netdev {
    char     name[16];
    uint8_t  mac[NET_MAC_LEN];
    int      link_up;                            // 1 = 链路 up
    int      present;                            // 1 = 已注册
    int    (*send)(const void* frame, int len);  // 发送以太网帧, 返回 0 成功
    int    (*poll)(void);                        // 取包 (驱动内部调用 net_rx_frame)
    // ---- 尾部追加: 无线扩展 (有线段保持默认 0, 不影响既有调用方) ----
    int      wireless;                           // 1 = 无线网卡
    int    (*wifi_scan)(int seconds);            // 开始扫描 (可选)
    int    (*wifi_scan_cancel)(void);            // 停止扫描 (可选)
    int    (*wifi_connect)(const char* ssid, const char* password);  // 连接 (可选)
    int    (*wifi_disconnect)(void);             // 断开 (可选)
} netdev_t;

void      netdev_register(netdev_t* d);   // 驱动 init 中调用
netdev_t* netdev_get(void);               // 返回有线网卡; 无则返回 0
netdev_t* netdev_get_wifi(void);          // 返回已注册的无线网卡; 无则返回 0
void      net_set_wifi_ops(const netdev_t* wifi);  // 登记无线网卡 (等价 wireless=1 注册)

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
    link_type_t link_type;                  // 生效链路: 未连接/有线/无线 (尾部追加)
    uint8_t  dns_servers[DNS_MAX_NAMESERVERS][NET_IP_LEN]; // DHCP/静态提供的 nameserver 列表 (B4)
    int      dns_count;                     // nameserver 数量
} net_status_t;

int  net_init(void);                       // 绑定已注册网卡并起协议栈 (无网卡返回 -1)
void net_poll(void);                       // 周期驱动: 收包 + DHCP/ARP 超时处理
void net_get_status(net_status_t* st);
link_type_t net_active_link(void);          // 当前生效链路类型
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
// 成功后调用方拥有该句柄，必须恰好 close 一次；断网使其失效但不释放槽。
// close 后不得再使用该句柄。连接失败时 *out 为 NULL，不需要 close。
int  net_tcp_connect(const uint8_t dst[4], uint16_t port, void** out, int timeout_ms);
// Start a handshake without waiting. The caller owns *out even while pending.
int  net_tcp_connect_start(const uint8_t dst[4], uint16_t port, void** out);
// Linux-compatible POLLIN/POLLOUT/POLLERR/POLLHUP bits; never consumes RX data.
int  net_tcp_poll(void* conn);
int  net_tcp_error(void* conn); // positive Linux errno, zero while healthy/pending
int  net_tcp_local_address(void* conn, uint8_t ip[4], uint16_t* port);
int  net_tcp_send(void* conn, const void* data, int len);          // 返回发送字节数
int  net_tcp_recv(void* conn, void* buf, int cap, int timeout_ms);  // >0 字节 / 0 对端关闭 / -1 超时或失效
void net_tcp_close(void* conn);

// P0B.4: 连接槽代次与有效性 (A04 旧句柄串扰修复)
uint32_t net_tcp_generation(void* conn);   // 0 = 无效句柄
int      net_tcp_valid(void* conn);        // 1 = 仍有效

// HTTP GET 下载: 解析 URL -> DNS -> TCP -> GET -> 读响应。
// out 写入响应 body (最多 out_cap 字节); *body_offset 置 0; 返回 body 字节数(>=0) 或负错误码。
// 仅支持 HTTP；无网卡、未获得地址、超时或响应不完整时返回错误，不生成模拟内容。
int  net_wget(const char* url, char* out, int out_cap, int* body_offset, net_log_fn log);

#endif // NET_H

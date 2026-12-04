// dns_client.h - DNS 客户端模块 (B4 P4-DNS)
//
// 提供 RFC 1035 DNS 报文构造与解析、TTL 缓存、多 nameserver 轮询、
// A+AAAA 双栈查询。net.c 的 net_dns_resolve 调用本模块。
//
// 设计:
//   * 报文构造/解析为纯函数, 不依赖网络栈, 便于单元测试
//   * 缓存使用 get_ticks() 做 TTL 过期判定
//   * nameserver 来源: /etc/resolv.conf 或 DHCP 提供的 g_st.dns
#ifndef DNS_CLIENT_H
#define DNS_CLIENT_H

#include <stdint.h>

#define DNS_CACHE_SIZE       64
#define DNS_MAX_IPS          8
#define DNS_HOST_MAX         256
#define DNS_QUERY_TIMEOUT_MS 2000
#define DNS_MAX_NAMESERVERS  3
#define DNS_PACKET_MAX       512

// DNS 记录类型 (RFC 1035)
#define DNS_TYPE_A     1
#define DNS_TYPE_AAAA  28
#define DNS_CLASS_IN   1

// 地址族 (与 Linux AF_INET/AF_INET6 一致)
#define DNS_AF_UNSPEC  0
#define DNS_AF_INET    2
#define DNS_AF_INET6   10

// 缓存条目
typedef struct {
    char     host[DNS_HOST_MAX];
    uint8_t  ips[DNS_MAX_IPS][16];
    int      ip_family[DNS_MAX_IPS];
    int      ip_count;
    uint32_t expire_tick;
    uint32_t last_used_tick;
    int      in_use;
} dns_cache_entry_t;

// 错误码
#define DNS_EAI_NODATA  -1

// UDP 传输回调: 向 nameserver 发送查询并等待响应
// 返回响应长度(>0)或 -1(失败/超时)
typedef int (*dns_transport_fn)(const uint8_t* ns_ip,
                                 const uint8_t* query, int qlen,
                                 uint8_t* response, int resp_cap,
                                 int timeout_ms);

// ---- 高级接口 ----
void dns_client_init(void);
int  dns_client_resolve(const char* host, int family,
                         uint8_t ips[][16], int* ip_family, int max,
                         int timeout_ms);
void dns_client_cache_flush(void);
void dns_client_set_transport(dns_transport_fn fn);

// ---- 报文构造与解析 (纯函数, 供测试和 net.c 调用) ----
int  dns_build_query(uint8_t* buf, int size, uint16_t id,
                     const char* host, uint16_t qtype);
int  dns_parse_response(const uint8_t* msg, int len, uint16_t expected_id,
                        uint16_t expected_qtype,
                        uint8_t ips_out[][16], int* ip_family, int max_ips,
                        uint32_t* ttl_out);

// ---- 缓存接口 ----
int  dns_cache_lookup(const char* host, int family,
                      uint8_t ips[][16], int* ip_family, int max);
void dns_cache_insert(const char* host, const uint8_t ips[][16],
                      const int* ip_family, int ip_count, uint32_t ttl);
void dns_cache_reset(void);

// ---- nameserver 管理 ----
int  dns_get_nameservers(uint8_t ns_out[][4], int max);
void dns_set_nameservers(const uint8_t ns[][4], int count);
int  dns_parse_resolv_conf(const char* text);

#endif // DNS_CLIENT_H
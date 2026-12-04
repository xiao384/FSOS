// net.c - 极简 IPv4 协议栈: 以太网 / ARP / IPv4 / ICMP(echo) / UDP / DHCP
//
// 设计: 全部轮询, 无阻塞等待队列。net_poll() 由独立内核线程周期性调用,
//       命令行里的 ping/arp 也会在等待回复时调用 net_poll() (带重入保护)。
#include "net.h"
#include "kheap.h"
#include "serial.h"
#include "idt.h"          // get_ticks / sleep_ms
#include "sched.h"        // sched_create_thread
#include "dns_client.h"   // B4: DNS 客户端模块

// 前向声明: net_dns_transport 定义在文件尾部, 供 net_init 提前接线
static int net_dns_transport(const uint8_t* ns_ip, const uint8_t* query, int qlen,
                             uint8_t* response, int resp_cap, int timeout_ms);

// ---------------- 基础 ----------------
static const uint8_t MAC_BCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
static const uint8_t IP_ZERO[4]   = {0,0,0,0};
static const uint8_t IP_BCAST[4]  = {255,255,255,255};

static void n_memcpy(void* d, const void* s, int n) { uint8_t* a=(uint8_t*)d; const uint8_t* b=(const uint8_t*)s; for(int i=0;i<n;i++) a[i]=b[i]; }
static void n_memset(void* d, int v, int n) { uint8_t* a=(uint8_t*)d; for(int i=0;i<n;i++) a[i]=(uint8_t)v; }
static int  ip_eq(const uint8_t a[4], const uint8_t b[4]) { return a[0]==b[0]&&a[1]==b[1]&&a[2]==b[2]&&a[3]==b[3]; }
static uint16_t rd16(const uint8_t* p) { return (uint16_t)((p[0]<<8)|p[1]); }
static uint32_t rd32(const uint8_t* p) { return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3]; }
static void wr16(uint8_t* p, uint16_t v) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }

// Internet 校验和 (RFC1071)
static uint16_t csum16(const void* data, int len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t sum = 0;
    for (int i = 0; i + 1 < len; i += 2) sum += (uint32_t)((p[i] << 8) | p[i+1]);
    if (len & 1) sum += (uint32_t)(p[len-1] << 8);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}
static uint16_t transport_csum(const uint8_t* ip, uint8_t proto, const uint8_t* seg, int len) {
    uint8_t pseudo[12]; n_memcpy(pseudo,ip+12,8); pseudo[8]=0; pseudo[9]=proto; wr16(pseudo+10,(uint16_t)len);
    uint32_t sum=(uint16_t)~csum16(pseudo,12)+(uint32_t)(uint16_t)~csum16(seg,len);
    while (sum>>16) sum=(sum&65535)+(sum>>16);
    return (uint16_t)~sum;
}

// ---------------- 状态 ----------------
static netdev_t*    g_nd;        // 有线网卡 (wireless=0)
static netdev_t*    g_wifi_nd;   // 无线网卡 (wireless=1)
static net_status_t g_st;
static volatile int g_poll_lock;
static volatile int g_ping_busy, g_dns_busy, g_dns_transport_busy, g_wget_busy;
static netdev_t* g_selected_nd;
static netdev_t* g_receiving_nd;

typedef struct { uint8_t ip[4], mac[6]; uint32_t age; int valid; } arp_ent_t;
static arp_ent_t g_arp[16];

// 前向声明 (net_rx_frame 需要分发到 TCP / DNS)
static void tcp_input(const uint8_t* srcip, const uint8_t* seg, int tlen);
static void dns_handle(const uint8_t* udp, int ulen);
static int g_dns_sport;          // 当前 DNS 查询使用的本地 UDP 端口
static void tcp_reset_all(void);
static void tcp_tick(void);

// B4: DNS 原始响应捕获 (供 dns_client transport 回调使用)
static uint8_t  g_dns_raw[DNS_PACKET_MAX];
static int      g_dns_raw_len;
static volatile int g_dns_raw_got;
static uint8_t  g_dns_expected_src[4];  // 当前查询的 nameserver IP

static int same_subnet(const uint8_t a[4], const uint8_t b[4], const uint8_t m[4]) {
    for (int i=0;i<4;i++) if (((a[i]^b[i]) & m[i]) != 0) return 0;
    return 1;
}

// ---------------- 网卡注册 ----------------
void netdev_register(netdev_t* d) {
    if (!d) return;
    d->present = 1;
    if (d->wireless) g_wifi_nd = d;   // 无线网卡独立登记, 不覆盖有线
    else             g_nd = d;
}
netdev_t* netdev_get(void) { return g_nd; }
netdev_t* netdev_get_wifi(void) { return g_wifi_nd; }
void net_set_wifi_ops(const netdev_t* wifi) {
    g_wifi_nd = (netdev_t*)wifi;
    if (g_wifi_nd) g_wifi_nd->wireless = 1;
}

// ---------------- 生效链路选择 (有线优先 / 无线回退) ----------------
static int net_has_adapter(void) { return (g_nd || g_wifi_nd) ? 1 : 0; }
static netdev_t* net_active_dev(void) {
    if (g_nd && g_nd->link_up) return g_nd;
    if (g_wifi_nd && g_wifi_nd->link_up) return g_wifi_nd;
    return g_nd ? g_nd : g_wifi_nd;
}
link_type_t net_active_link(void) {
    if (g_nd && g_nd->link_up) return LINK_WIRED;
    if (g_wifi_nd && g_wifi_nd->link_up) return LINK_WIRELESS;
    return LINK_NONE;
}

// ---------------- 以太网 ----------------
static int eth_send(const uint8_t dst[6], uint16_t type, const void* payload, int len) {
    uint8_t g_frame[1514];
    netdev_t* nd = net_active_dev();
    if (!nd || !g_st.enabled || !nd->link_up || !nd->send) return -1;
    if (!payload || len < 0 || len > (int)sizeof(g_frame) - 14) return -1;
    n_memcpy(g_frame, dst, 6);
    n_memcpy(g_frame + 6, nd->mac, 6);
    g_frame[12] = (uint8_t)(type >> 8);
    g_frame[13] = (uint8_t)type;
    n_memcpy(g_frame + 14, payload, len);
    if (nd->send(g_frame, len + 14) != 0) return -1;
    g_st.tx_packets++;
    return 0;
}

// ---------------- ARP ----------------
static void arp_cache(const uint8_t ip[4], const uint8_t mac[6]) {
    for (int i=0;i<16;i++) if (g_arp[i].valid && ip_eq(g_arp[i].ip, ip)) { n_memcpy(g_arp[i].mac, mac, 6); g_arp[i].age = get_ticks(); return; }
    for (int i=0;i<16;i++) if (!g_arp[i].valid) { n_memcpy(g_arp[i].ip, ip, 4); n_memcpy(g_arp[i].mac, mac, 6); g_arp[i].age = get_ticks(); g_arp[i].valid = 1; g_st.arp_entries++; return; }
    n_memcpy(g_arp[0].ip, ip, 4); n_memcpy(g_arp[0].mac, mac, 6); g_arp[0].age = get_ticks(); g_arp[0].valid = 1;
}
static int arp_lookup(const uint8_t ip[4], uint8_t mac_out[6]) {
    for (int i=0;i<16;i++)
        if (g_arp[i].valid && ip_eq(g_arp[i].ip, ip)) { n_memcpy(mac_out, g_arp[i].mac, 6); return 0; }
    return -1;
}
static int arp_send(uint16_t op, const uint8_t tip[4], const uint8_t tmac[6]) {
    uint8_t p[28];
    netdev_t* nd = net_active_dev();
    if (!nd) return -1;
    wr16(p + 0, 1);            // htype = Ethernet
    wr16(p + 2, 0x0800);       // ptype = IPv4
    p[4] = 6; p[5] = 4;
    wr16(p + 6, op);
    n_memcpy(p + 8,  nd->mac, 6);
    n_memcpy(p + 14, g_st.ip, 4);
    n_memcpy(p + 18, tmac, 6);
    n_memcpy(p + 24, tip, 4);
    return eth_send(ip_eq(tip, IP_BCAST) ? MAC_BCAST : tmac, 0x0806, p, 28);
}
int net_arp_resolve(const uint8_t ip[4], uint8_t mac_out[6], int timeout_ms) {
    if (!net_has_adapter() || !g_st.enabled || !ip || !mac_out) return -1;
    if (arp_lookup(ip, mac_out) == 0) return 0;
    if (arp_send(1, ip, MAC_BCAST) != 0) return -1;
    uint32_t t0 = get_ticks();
    while ((int)(get_ticks() - t0) < timeout_ms) {
        net_poll();
        if (arp_lookup(ip, mac_out) == 0) return 0;
        sleep_ms(2);
    }
    return -1;
}

// ---------------- IPv4 ----------------
static int ip_send_to(const uint8_t dmac[6], const uint8_t dst[4], uint8_t proto,
                      const void* payload, int len) {
    uint8_t g_txip[1500];
    if (len < 0 || len > 1480) return -1;
    int total = 20 + len;
    uint8_t* h = g_txip;
    h[0] = 0x45; h[1] = 0;
    wr16(h + 2, (uint16_t)total);
    wr16(h + 4, (uint16_t)(get_ticks() & 0xFFFF));   // id
    wr16(h + 6, 0x4000);                             // DF
    h[8] = 64; h[9] = proto;
    wr16(h + 10, 0);                                 // 校验和
    n_memcpy(h + 12, g_st.ip, 4);
    n_memcpy(h + 16, dst, 4);
    wr16(h + 10, csum16(h, 20));
    n_memcpy(h + 20, payload, len);
    return eth_send(dmac, 0x0800, h, total);
}
// 目的不在同网段 -> 先发给网关
static int ip_send(const uint8_t dst[4], uint8_t proto, const void* payload, int len) {
    if (!g_st.enabled || ip_eq(g_st.ip, IP_ZERO)) return -1;
    const uint8_t* hop = same_subnet(dst, g_st.ip, g_st.mask) ? dst : g_st.gw;
    if (ip_eq(hop, IP_ZERO)) return -1;
    uint8_t mac[6];
    if (net_arp_resolve(hop, mac, 1500) != 0) return -1;
    return ip_send_to(mac, dst, proto, payload, len);
}

// ---------------- UDP ----------------
static int udp_send(const uint8_t dmac[6], const uint8_t dst[4], uint16_t sport, uint16_t dport,
                    const void* payload, int len) {
    uint8_t p[600];
    if (len < 0 || len > (int)sizeof(p) - 8) return -1;
    wr16(p + 0, sport); wr16(p + 2, dport);
    wr16(p + 4, (uint16_t)(len + 8));
    wr16(p + 6, 0);                       // 校验和 0 = 不校验 (IPv4 允许)
    n_memcpy(p + 8, payload, len);
    return ip_send_to(dmac, dst, 17, p, len + 8);
}

// ---------------- ICMP ----------------
static int      g_icmp_wait_seq;
static volatile int g_icmp_got;
static uint32_t g_icmp_sent_t, g_icmp_rtt;
static uint8_t g_icmp_target[4];

static int icmp_send_echo(const uint8_t dst[4], int seq) {
    uint8_t p[8 + 32];
    p[0] = 8; p[1] = 0; wr16(p + 2, 0);
    wr16(p + 4, 0x1234);                  // id
    wr16(p + 6, (uint16_t)seq);
    for (int i = 0; i < 32; i++) p[8 + i] = (uint8_t)('a' + (i % 26));
    wr16(p + 2, csum16(p, 8 + 32));
    return ip_send(dst, 1, p, 8 + 32);
}
static int net_ping_real(const uint8_t ip[4], int timeout_ms) {
    if (!net_has_adapter() || !g_st.enabled || !ip) return -1;
    if (ip_eq(g_st.ip, IP_ZERO)) return -1;          // 还没拿到地址
    static uint16_t seq = 0;
    g_icmp_wait_seq = ++seq;
    g_icmp_got = 0;
    n_memcpy(g_icmp_target, ip, 4);
    g_icmp_sent_t = get_ticks();
    if (icmp_send_echo(ip, g_icmp_wait_seq) != 0) return -1;
    uint32_t t0 = g_icmp_sent_t;
    while ((int)(get_ticks() - t0) < timeout_ms) {
        net_poll();
        if (g_icmp_got) return (int)g_icmp_rtt;
        sleep_ms(2);
    }
    return -1;
}
int net_ping(const uint8_t ip[4], int timeout_ms) {
    if (__sync_lock_test_and_set(&g_ping_busy,1)) return -1;
    int r=net_ping_real(ip,timeout_ms);
    __sync_lock_release(&g_ping_busy); return r;
}

// ---------------- DHCP ----------------
static int      g_dhcp_state;            // 0 静态/空闲 1 DISCOVER 2 REQUEST 3 BOUND 4 RENEW 5 REBIND -1 重试等待
static uint32_t g_dhcp_xid, g_dhcp_t0;
static int      g_dhcp_tries;
static uint8_t  g_dhcp_server[4];
static uint8_t  g_dhcp_offer[4];
static int      g_dhcp_auto = 1, g_dhcp_pending_arp;
static uint32_t g_dhcp_lease_tick, g_dhcp_request_tick, g_dhcp_retry_ms;
static uint64_t g_dhcp_elapsed, g_dhcp_lease_ms, g_dhcp_t1_ms, g_dhcp_t2_ms;
static uint8_t g_static_ip[4], g_static_mask[4], g_static_gw[4];

static void clear_addresses(void) {
    n_memset(g_st.ip, 0, 4); n_memset(g_st.mask, 0, 4);
    n_memset(g_st.gw, 0, 4); n_memset(g_st.dns, 0, 4);
    n_memset(g_st.dns_servers, 0, sizeof(g_st.dns_servers));
    g_st.dns_count = 0;
    g_st.dhcp_bound = 0;
    n_memset(g_arp, 0, sizeof(g_arp)); g_st.arp_entries = 0;
    g_dns_sport = 0; g_icmp_got = 0;
    g_dns_raw_got = 0;
    g_dhcp_lease_ms = 0; g_dhcp_elapsed = 0;
    g_dhcp_pending_arp = 0;
    dns_client_cache_flush();
    tcp_reset_all();
}

int net_dhcp_progress(void) {
    return g_st.dhcp_bound ? 1 : (g_dhcp_state < 0 ? -1 : (g_dhcp_state == 0 ? 2 : 0));
}

static int dhcp_send(uint8_t type) {
    uint8_t p[300];
    n_memset(p, 0, sizeof(p));
    p[0] = 1; p[1] = 1; p[2] = 6; p[3] = 0;
    p[4]=(uint8_t)(g_dhcp_xid>>24); p[5]=(uint8_t)(g_dhcp_xid>>16);
    p[6]=(uint8_t)(g_dhcp_xid>>8);  p[7]=(uint8_t)g_dhcp_xid;
    int renewing = g_dhcp_state == 4 || g_dhcp_state == 5;
    if (renewing) n_memcpy(p + 12, g_st.ip, 4); // ciaddr: 已租用地址
    else wr16(p + 10, 0x8000);                // 初次分配要求广播应答
    n_memcpy(p + 28, net_active_dev()->mac, 6);   // chaddr[0..5]
    p[236] = 0x63; p[237] = 0x82; p[238] = 0x53; p[239] = 0x63;   // magic cookie
    int o = 240;
    p[o++] = 53; p[o++] = 1; p[o++] = type;                        // 53: DHCP Message Type
    if (type == 3 && !renewing) {
        p[o++] = 50; p[o++] = 4; n_memcpy(p + o, g_dhcp_offer, 4); o += 4;
        p[o++] = 54; p[o++] = 4; n_memcpy(p + o, g_dhcp_server, 4); o += 4;
    }
    p[o++] = 55; p[o++] = 6; p[o++] = 1; p[o++] = 3; p[o++] = 6;
    p[o++] = 51; p[o++] = 58; p[o++] = 59;
    p[o++] = 255;
    uint8_t mac[6]; const uint8_t* dst = IP_BCAST; const uint8_t* dmac = MAC_BCAST;
    g_dhcp_pending_arp = 0;
    if (g_dhcp_state == 4) {
        const uint8_t* hop = same_subnet(g_dhcp_server,g_st.ip,g_st.mask) ? g_dhcp_server : g_st.gw;
        if (ip_eq(hop, IP_ZERO)) return -1;
        if (arp_lookup(hop,mac) != 0) {
            // net_poll 持有收包锁；不能在此阻塞等待 ARP。
            g_dhcp_pending_arp = 1;
            return arp_send(1,hop,MAC_BCAST) == 0 ? 1 : -1;
        }
        dst = g_dhcp_server; dmac = mac;
    }
    int r = udp_send(dmac, dst, 68, 67, p, o);
    if (r == 0 && type == 3) g_dhcp_request_tick = get_ticks();
    return r;
}

int net_dhcp_start(void) {
    netdev_t* nd = net_active_dev();
    g_dhcp_auto = 1;
    g_dhcp_t0 = get_ticks();
    if (!nd || !g_st.enabled || !nd->link_up) { g_dhcp_state = -1; return -1; }
    clear_addresses();
    g_dhcp_xid = (get_ticks() ^ 0x5A5A0000u) + g_dhcp_xid + 1u;
    g_dhcp_state = 1;
    g_dhcp_tries = 0;
    g_dhcp_t0 = get_ticks();
    if (dhcp_send(1) != 0) { g_dhcp_state = -1; return -1; }
    return 0;
}

static void dhcp_handle(const uint8_t* udp, int ulen) {
    if (g_dhcp_state != 1 && g_dhcp_state != 2 && g_dhcp_state != 4 && g_dhcp_state != 5) return;
    if (ulen < 8 + 240 || rd16(udp) != 67) return;
    const uint8_t* p = udp + 8;                    // BOOTP 起始
    int plen = ulen - 8;
    if (p[0] != 2 || p[1] != 1 || p[2] != 6) return;
    { netdev_t* nd = net_active_dev(); if (!nd) return;
      for (int i=0;i<6;i++) if (p[28+i] != nd->mac[i]) return; }
    if (p[236] != 0x63 || p[237] != 0x82 || p[238] != 0x53 || p[239] != 0x63) return;
    uint32_t xid = ((uint32_t)p[4]<<24)|((uint32_t)p[5]<<16)|((uint32_t)p[6]<<8)|p[7];
    if (xid != g_dhcp_xid) return;
    // 解析选项
    int type = 0, o = 240;
    uint8_t mask[4] = {0}, gw[4] = {0}, dns[4] = {0}, server[4] = {0};
    uint8_t servers[DNS_MAX_NAMESERVERS][4] = {{0}};
    int dns_count = 0, has_mask = 0, has_gw = 0, has_dns = 0;
    uint32_t lease = 3600, t1 = 0, t2 = 0;
    int ended = 0;
    while (o < plen) {
        int code = p[o++];
        if (code == 255) { ended = 1; break; }
        if (code == 0) continue;
        if (o >= plen) return;
        int l = p[o++];
        if (l > plen - o) return;
        if (code == 53 && l == 1) type = p[o];
        else if (code == 1 && l == 4) { n_memcpy(mask,p+o,4); has_mask=1; }
        else if (code == 3 && l >= 4 && !(l & 3)) { n_memcpy(gw,p+o,4); has_gw=1; }
        else if (code == 6  && l >= 4) {
            if (l & 3) return;
            n_memcpy(dns, p + o, 4);                          // 兼容旧字段: 首个 nameserver
            int n = l / 4; if (n > DNS_MAX_NAMESERVERS) n = DNS_MAX_NAMESERVERS;
            for (int i = 0; i < n; i++) n_memcpy(servers[i], p + o + i * 4, 4);
            dns_count = n; has_dns = 1;
        }
        else if (code == 54 && l == 4) n_memcpy(server, p + o, 4);
        else if (code == 51 && l == 4) lease = rd32(p + o);
        else if (code == 58 && l == 4) t1 = rd32(p + o);
        else if (code == 59 && l == 4) t2 = rd32(p + o);
        o += l;
    }
    if (!ended || ip_eq(server, IP_ZERO)) return;
    if (type == 6 && (g_dhcp_state == 2 || g_dhcp_state == 4 || g_dhcp_state == 5) &&
        (g_dhcp_state == 5 || ip_eq(server, g_dhcp_server))) {
        clear_addresses(); g_dhcp_state = -1; g_dhcp_t0 = get_ticks(); return;
    }
    int renewing = g_dhcp_state == 4 || g_dhcp_state == 5;
    const uint8_t* address = renewing && ip_eq(p + 16, IP_ZERO) ? g_st.ip : p + 16;
    if (ip_eq(address, IP_ZERO) || address[0] >= 224 || !lease) return;
    if (type == 2 && g_dhcp_state == 1) {           // OFFER -> REQUEST
        n_memcpy(g_dhcp_offer, p + 16, 4);
        n_memcpy(g_dhcp_server, server, 4);
        g_dhcp_state = 2;
        g_dhcp_tries = 0;
        if (dhcp_send(3) != 0) g_dhcp_state = -1;
        g_dhcp_t0 = get_ticks();
    } else if (type == 5 &&
               ((g_dhcp_state == 2 && ip_eq(server,g_dhcp_server) && ip_eq(address,g_dhcp_offer)) ||
                (renewing && (g_dhcp_state == 5 || ip_eq(server,g_dhcp_server)) && ip_eq(address,g_st.ip)))) {
        // 只有完整、匹配的 ACK 可以改变配置；OFFER、伪造或截断包不能污染 DNS。
        n_memcpy(g_st.ip, address, 4);
        if (has_mask || !renewing) n_memcpy(g_st.mask, mask, 4);
        if (has_gw || !renewing) n_memcpy(g_st.gw, gw, 4);
        if (has_dns || !renewing) {
            n_memcpy(g_st.dns, dns, 4);
            n_memcpy(g_st.dns_servers, servers, sizeof(servers)); g_st.dns_count = dns_count;
            dns_client_cache_flush();
        }
        n_memcpy(g_dhcp_server, server, 4);
        g_dhcp_lease_ms = lease == 0xFFFFFFFFu ? 0 : (uint64_t)lease * 1000u;
        g_dhcp_t1_ms = (uint64_t)t1 * 1000u; g_dhcp_t2_ms = (uint64_t)t2 * 1000u;
        if (!t1 || !t2 || t1 >= t2 || t2 >= lease) {
            g_dhcp_t1_ms = g_dhcp_lease_ms / 2; g_dhcp_t2_ms = g_dhcp_lease_ms * 7 / 8;
        }
        g_dhcp_lease_tick = get_ticks();
        g_dhcp_elapsed = (uint32_t)(g_dhcp_lease_tick - g_dhcp_request_tick);
        g_dhcp_pending_arp = 0;
        g_st.dhcp_bound = 1;
        g_dhcp_state = 3;
    }
}

// ---------------- 收包分发 ----------------
void net_rx_frame(const void* frame, int len) {
    const uint8_t* f = (const uint8_t*)frame;
    if (!f || len < 14 || !net_has_adapter() || !g_st.enabled) return;
    // 两张适配器共用协议栈时，只接收当前配置所属链路的数据。
    if (g_receiving_nd && (g_receiving_nd != net_active_dev() || g_receiving_nd != g_selected_nd)) return;
    netdev_t* nd = net_active_dev();
    if (!nd || !nd->link_up) return;
    int ours = 1, broadcast = 1;
    for (int i=0;i<6;i++) { if (f[i] != nd->mac[i]) ours=0; if (f[i] != 255) broadcast=0; }
    if (!ours && !broadcast) return;
    g_st.rx_packets++;
    uint16_t et = rd16(f + 12);
    const uint8_t* pay = f + 14;
    int plen = len - 14;

    if (et == 0x0806 && plen >= 28) {                       // ARP
        if (rd16(pay) != 1 || rd16(pay + 2) != 0x0800 || pay[4] != 6 || pay[5] != 4) return;
        uint16_t op = rd16(pay + 6);
        if (op != 1 && op != 2) return;
        const uint8_t* sip = pay + 14, *sma = pay + 8;
        const uint8_t* tip = pay + 24;
        if (ip_eq(g_st.ip, IP_ZERO) || !ip_eq(tip, g_st.ip)) return;
        if (!ip_eq(sip, IP_ZERO)) arp_cache(sip, sma);
        if (op == 1) arp_send(2, sip, sma);
        return;
    }
    if (et != 0x0800 || plen < 20) return;                  // IPv4
    if ((pay[0] >> 4) != 4) return;
    int ihl = (pay[0] & 0x0F) * 4;
    if (ihl < 20 || ihl > plen || csum16(pay, ihl) != 0) return;
    int iptotal = rd16(pay + 2);
    if (iptotal < ihl || iptotal > plen) return;
    if (rd16(pay + 6) & 0x3FFF) return;             // 分片重组尚未实现，拒绝所有分片
    if (!ip_eq(pay + 16, g_st.ip) && !ip_eq(pay + 16, IP_BCAST)) return;
    uint8_t proto = pay[9];
    const uint8_t* l4 = pay + ihl;
    int l4len = iptotal - ihl;

    if (proto == 1 && l4len >= 8) {                         // ICMP
        if (ip_eq(g_st.ip, IP_ZERO) || !ip_eq(pay + 16, g_st.ip) || csum16(l4, l4len) != 0 || l4[1] != 0) return;
        uint8_t type = l4[0];
        if (type == 8) {                                    // echo request -> 回显
            uint8_t rep[1480];
            if (l4len > (int)sizeof(rep)) return;
            int n = l4len;
            n_memcpy(rep, l4, n);
            rep[0] = 0; rep[1] = 0; wr16(rep + 2, 0);
            wr16(rep + 2, csum16(rep, n));
            ip_send_to(f + 6, pay + 12, 1, rep, n);
        } else if (type == 0 && l4len >= 8) {               // echo reply
            if (rd16(l4 + 4) == 0x1234 && rd16(l4 + 6) == (uint16_t)g_icmp_wait_seq && ip_eq(pay + 12, g_icmp_target)) {
                g_icmp_rtt = get_ticks() - g_icmp_sent_t;
                g_icmp_got = 1;
            }
        }
        return;
    }
    if (proto == 17 && l4len >= 8) {                        // UDP
        int ulen = rd16(l4 + 4);
        if (ulen < 8 || ulen > l4len) return;
        if (rd16(l4+6) && transport_csum(pay,17,l4,ulen)) return;
        uint16_t dport = rd16(l4 + 2);
        if (dport == 68) dhcp_handle(l4, ulen);
        else if (g_dns_sport && dport == g_dns_sport && rd16(l4) == 53 &&
                 (ip_eq(pay + 12, g_dns_expected_src) || ip_eq(pay + 12, g_st.dns)))
            dns_handle(l4 + 8, ulen - 8);
        return;
    }
    if (proto == 6 && l4len >= 20 && !ip_eq(g_st.ip, IP_ZERO) && ip_eq(pay + 16, g_st.ip)) {
        if (transport_csum(pay,6,l4,l4len)) return;
        tcp_input(pay + 12, l4, l4len);
        return;
    }
}

// ---------------- 周期驱动 ----------------
static void dhcp_renew_send(void) {
    g_dhcp_t0 = get_ticks();
    uint64_t until = (g_dhcp_state == 4 ? g_dhcp_t2_ms : g_dhcp_lease_ms);
    uint64_t interval = until > g_dhcp_elapsed ? (until - g_dhcp_elapsed) / 2 : 0;
    if (interval < 60000) interval = 60000;
    if (interval > 0x7FFFFFFFu) interval = 0x7FFFFFFFu;
    g_dhcp_retry_ms = (uint32_t)interval;
    if (dhcp_send(3) != 0 || g_dhcp_pending_arp) g_dhcp_retry_ms = 1000;
}

static void dhcp_tick(void) {
    uint32_t now = get_ticks();
    if (g_st.dhcp_bound && g_dhcp_lease_ms) {
        // 用每次轮询的增量累计 64 位租期，跨 32 位毫秒时钟回绕仍正确。
        g_dhcp_elapsed += (uint32_t)(now - g_dhcp_lease_tick); g_dhcp_lease_tick = now;
        if (g_dhcp_elapsed >= g_dhcp_lease_ms) { net_dhcp_start(); return; }
        if (g_dhcp_state != 5 && g_dhcp_elapsed >= g_dhcp_t2_ms) {
            if (g_dhcp_state==3) g_dhcp_xid=(now ^ 0x5A5A0000u)+g_dhcp_xid+1u;
            g_dhcp_state = 5; dhcp_renew_send(); return;
        }
        if (g_dhcp_state == 3 && g_dhcp_elapsed >= g_dhcp_t1_ms) {
            g_dhcp_state = 4;
            g_dhcp_xid = (now ^ 0x5A5A0000u) + g_dhcp_xid + 1u;
            dhcp_renew_send(); return;
        }
        if ((g_dhcp_state == 4 || g_dhcp_state == 5) && now-g_dhcp_t0 >= g_dhcp_retry_ms)
            dhcp_renew_send();
    }
    if (g_dhcp_state == 1 || g_dhcp_state == 2) {
        if (now - g_dhcp_t0 > 1000) {
            g_dhcp_t0 = now;
            if (++g_dhcp_tries > 4) g_dhcp_state = -1;
            else if (dhcp_send(g_dhcp_state == 1 ? 1 : 3) != 0) g_dhcp_state = -1;
        }
    } else if (g_dhcp_state < 0 && g_dhcp_auto && now-g_dhcp_t0 >= 10000) {
        net_dhcp_start(); // DHCP 服务暂时不可用，不要求用户反复点击重新申请
    }
}

static void restore_static_addresses(void) {
    n_memcpy(g_st.ip,g_static_ip,4); n_memcpy(g_st.mask,g_static_mask,4); n_memcpy(g_st.gw,g_static_gw,4);
    g_dhcp_state = 0;
}

void net_poll(void) {
    if (!net_has_adapter()) return;
    if (__sync_lock_test_and_set(&g_poll_lock,1)) return;
    if (g_nd && g_nd->poll) { g_receiving_nd=g_nd; g_nd->poll(); }
    if (g_wifi_nd && g_wifi_nd->poll) { g_receiving_nd=g_wifi_nd; g_wifi_nd->poll(); }
    g_receiving_nd = 0;
    int was_up = g_st.link_up;
    netdev_t* nd = net_active_dev();
    int changed = nd != g_selected_nd;
    if (changed) {
        g_selected_nd = nd;
        n_memcpy(g_st.mac,nd->mac,6);
        n_memset(g_st.nic_name,0,sizeof(g_st.nic_name));
        for (int i=0;i<15 && nd->name[i];i++) g_st.nic_name[i]=nd->name[i];
    }
    g_st.link_up = (net_active_link() != LINK_NONE) ? 1 : 0;
    g_st.link_type = net_active_link();
    if (!g_st.enabled) { __sync_lock_release(&g_poll_lock); return; }
    if (changed || (was_up && !g_st.link_up)) {
        clear_addresses(); g_dhcp_state = -1; g_dhcp_t0 = get_ticks();
    }
    if (!g_st.link_up) {
        __sync_lock_release(&g_poll_lock); return;
    }
    if (!was_up || changed) {
        if (g_dhcp_auto) net_dhcp_start(); else restore_static_addresses();
    }
    dhcp_tick();
    tcp_tick();
    for (int i=0;i<16;i++) if (g_arp[i].valid && (uint32_t)(get_ticks()-g_arp[i].age) >= 300000) {
        g_arp[i].valid=0; if (g_st.arp_entries) g_st.arp_entries--;
    }
    __sync_lock_release(&g_poll_lock);
}

// ---- 异步自检: DHCP 绑定后打印到串口并 ping 网关 (确定性验证, 不拖慢启动) ----
static void net_klog(const char* s) { while (*s) serial_debug_putc(*s++); }
static void net_selftest_step(void) {
    static int phase = 0;                 // 0 等待 DHCP, 1 ping 网关, 2 完成
    static int retry_reported;
    char b[24];
    if (phase == 0) {
        if (g_dhcp_state == 3) {
            net_klog("net: DHCP bound ip=");
            net_klog(net_ip_str(g_st.ip, b));
            net_klog(" mask="); net_klog(net_ip_str(g_st.mask, b));
            net_klog(" gw=");   net_klog(net_ip_str(g_st.gw, b));
            net_klog(" dns=");  net_klog(net_ip_str(g_st.dns, b));
            net_klog("\r\n");
            phase = 1;
        } else if (g_dhcp_state < 0) {
            if (!retry_reported) {
                net_klog("net: waiting for link / DHCP retry\r\n");
                retry_reported=1;
            }
        }
    } else if (phase == 1) {
        int rtt = net_ping(g_st.gw, 1200);
        if (rtt >= 0) {
            net_klog("net: ping gw ");
            net_klog(net_ip_str(g_st.gw, b));
            net_klog(" OK rtt=");
            { char t[12]; int n = 0, v = rtt; if (!v) t[n++] = '0';
              while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
              while (n) serial_debug_putc(t[--n]); }
            net_klog(" ms\r\n");
        } else {
            net_klog("net: ping gw FAILED\r\n");
        }
        phase = 2;
    }
}

static void net_thread(void) {
    for (;;) {
        net_poll();
        net_selftest_step();
        sleep_ms(5);
    }
}

// B4: DNS UDP 传输回调 (供 dns_client_resolve 调用); 定义见下方, 此处前向声明以便 net_init 接线。
static int net_dns_transport_real(const uint8_t* ns_ip, const uint8_t* query, int qlen,
                             uint8_t* response, int resp_cap, int timeout_ms);
int net_init(void) {
    netdev_t* nd = net_active_dev();
    n_memset(&g_st, 0, sizeof(g_st));
    n_memset(g_arp, 0, sizeof(g_arp));
    g_st.nic_present = net_has_adapter();
    g_st.enabled = net_has_adapter();
    g_selected_nd = nd; g_receiving_nd = 0;
    g_dhcp_auto = 1; g_dhcp_lease_ms = 0; g_dhcp_elapsed = 0; g_dhcp_pending_arp = 0;
    g_dhcp_state = 0;
    if (!nd) { serial_debug_putc('n'); return -1; }
    n_memcpy(g_st.mac, nd->mac, 6);
    for (int i = 0; i < 15 && nd->name[i]; i++) g_st.nic_name[i] = nd->name[i];
    g_st.link_up = nd->link_up;
    g_st.link_type = net_active_link();
    n_memcpy(g_st.ip, IP_ZERO, 4);
    n_memset(g_st.mask, 0, 4);
    g_dhcp_state = 0;
    sched_create_thread(net_thread, "net");      // 周期收包线程
    g_st.dhcp_bound = 0;
    net_dhcp_start();                            // 上电即尝试 DHCP
    dns_client_set_transport(net_dns_transport); // B4: 接线 DNS UDP 传输回调 (此前漏接, 导致 DNS 解析恒失败)
    dns_client_init();                           // 读取 /etc/resolv.conf, 无则回退 8.8.8.8
    serial_debug_putc('n');
    return 0;
}

void net_get_status(net_status_t* st) { if (st) *st = g_st; }

int net_set_enabled(int enabled) {
    if (!net_has_adapter()) return -1;
    enabled = enabled ? 1 : 0;
    if (enabled == g_st.enabled) return 0;
    g_st.enabled = enabled;
    clear_addresses();
    g_dhcp_state = 0;
    if (enabled) {
        if (g_dhcp_auto) {
            // 软件开关已开启；未插线时等待后续链路恢复，不误报没有网卡。
            if (!net_active_dev()->link_up) { g_dhcp_state=-1; g_dhcp_t0=get_ticks(); return 0; }
            return net_dhcp_start();
        }
        restore_static_addresses();
    }
    return 0;
}

void net_set_ip(const uint8_t ip[4], const uint8_t mask[4], const uint8_t gw[4]) {
    if (!g_st.enabled || !ip || !mask || !gw) return;
    clear_addresses();
    g_dhcp_auto = 0;
    g_dhcp_state = 0;
    n_memcpy(g_static_ip,ip,4); n_memcpy(g_static_mask,mask,4); n_memcpy(g_static_gw,gw,4);
    n_memcpy(g_st.ip, ip, 4);
    n_memcpy(g_st.mask, mask, 4);
    n_memcpy(g_st.gw, gw, 4);
    g_st.dhcp_bound = 0;
}

// ---------------- 文本输出 ----------------
const char* net_ip_str(const uint8_t ip[4], char* buf) {
    int o = 0;
    for (int i = 0; i < 4; i++) {
        int v = ip[i];
        if (v >= 100) buf[o++] = (char)('0' + v / 100);
        if (v >= 10)  buf[o++] = (char)('0' + (v / 10) % 10);
        buf[o++] = (char)('0' + v % 10);
        if (i < 3) buf[o++] = '.';
    }
    buf[o] = 0;
    return buf;
}
static void text_add(char* out, int cap, int* o, const char* text) {
    while (*text && *o < cap - 1) out[(*o)++] = *text++;
    if (cap > 0) out[*o] = 0;
}
static void text_num(char* out, int cap, int* o, uint32_t value) {
    char n[11]; int i = 10; n[i] = 0;
    do { n[--i] = (char)('0' + value % 10); value /= 10; } while (value);
    text_add(out, cap, o, n + i);
}
static void text_mac(char* out, int cap, int* o, const uint8_t mac[6]) {
    const char* h = "0123456789ABCDEF";
    for (int i=0;i<6;i++) { char n[4] = {h[mac[i] >> 4],h[mac[i] & 15],i==5 ? 0 : ':',0}; text_add(out,cap,o,n); }
}
int net_ifconfig(char* out, int cap) {
    if (!out || cap <= 0) return 0;
    int o = 0; char b[16]; out[0] = 0;
    if (!net_has_adapter()) { text_add(out,cap,&o,"net: no network adapter\r\n"); return o; }
    text_add(out,cap,&o,g_st.nic_name); text_add(out,cap,&o,"  HWaddr "); text_mac(out,cap,&o,g_st.mac);
    text_add(out,cap,&o,g_st.enabled ? "\r\n  Network: enabled" : "\r\n  Network: disabled");
    text_add(out,cap,&o,g_st.link_up ? "  Link: up\r\n  inet addr " : "  Link: down\r\n  inet addr ");
    text_add(out,cap,&o,net_ip_str(g_st.ip,b)); text_add(out,cap,&o,"  Mask "); text_add(out,cap,&o,net_ip_str(g_st.mask,b));
    text_add(out,cap,&o,"\r\n  Gateway "); text_add(out,cap,&o,net_ip_str(g_st.gw,b));
    text_add(out,cap,&o,"  DNS "); text_add(out,cap,&o,net_ip_str(g_st.dns,b));
    text_add(out,cap,&o,"\r\n  RX/TX "); text_num(out,cap,&o,g_st.rx_packets); text_add(out,cap,&o,"/"); text_num(out,cap,&o,g_st.tx_packets);
    text_add(out,cap,&o,g_st.dhcp_bound ? "\r\n  DHCP: bound\r\n" : "\r\n  DHCP: not bound\r\n");
    return o;
}
// 静态 ARP: 直接写入缓存, 跳过 ARP 请求 (测试固定网关/服务器, 或静态配置用)
int net_arp_dump(char* out, int cap) {
    if (!out || cap <= 0) return 0;
    int o = 0; char b[16]; out[0] = 0;
    for (int i=0;i<16;i++) if (g_arp[i].valid) {
        text_add(out,cap,&o,net_ip_str(g_arp[i].ip,b)); text_add(out,cap,&o,"  ");
        text_mac(out,cap,&o,g_arp[i].mac); text_add(out,cap,&o,"\r\n");
    }
    if (!g_st.arp_entries) text_add(out,cap,&o,"(arp cache empty)\r\n");
    return o;
}

// ============================================================================
//  DNS / TCP / HTTP(wget)  —— 域名解析 + TCP 连接 + 下载, 分阶段可观察
// ============================================================================
static net_log_fn g_net_log;
static void net_log(const char* m, int c) { if (g_net_log) g_net_log(m, c); }

// ---- 日志辅助 (拼字符串/整型/IP) ----
static void ls_a(char* b, int* o, const char* s) { while (*s && *o < 240) b[(*o)++] = *s++; }
static void ls_i(char* b, int* o, int v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) b[(*o)++] = t[--n];
}
static void ls_ip(char* b, int* o, const uint8_t ip[4]) { char s[16]; net_ip_str(ip, s); ls_a(b, o, s); }

// ---------------- DNS (RFC1035, UDP) ----------------
static int      g_dns_wait_id;
static volatile int g_dns_got;
static uint8_t  g_dns_ip[4];

static int dns_parse_ip(const char* s, uint8_t ip[4]) {
    int v[4], n = 0, cur = 0, dig = 0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') { cur = cur * 10 + (*s - '0'); dig = 1; if (cur > 255) return -1; }
        else if (*s == '.') { if (!dig || n >= 3) return -1; v[n++] = cur; cur = 0; dig = 0; }
        else return -1;
    }
    if (!dig || n != 3) return -1;
    v[n] = cur; for (int i = 0; i < 4; i++) ip[i] = (uint8_t)v[i];
    return 0;
}
static int udp_send_ip(const uint8_t dst[4], uint16_t sport, uint16_t dport, const void* payload, int len) {
    uint8_t p[600];
    if (len < 0 || len > (int)sizeof(p) - 8) return -1;
    wr16(p + 0, sport); wr16(p + 2, dport);
    wr16(p + 4, (uint16_t)(len + 8)); wr16(p + 6, 0);
    n_memcpy(p + 8, payload, len);
    return ip_send(dst, 17, p, len + 8);
}
/* Skip encoded names without following pointers; validate their wire bounds. */
static int dns_skip_name(const uint8_t* msg, int len, int off) {
    int labels = 0;
    while (off < len && ++labels <= 128) {
        int n = msg[off++];
        if (!n) return off;
        if ((n & 0xC0) == 0xC0) {
            if (off >= len || (((n & 63) << 8) | msg[off]) >= len) return -1;
            return off + 1;
        }
        if (n > 63 || n > len - off) return -1;
        off += n;
    }
    return -1;
}
static void dns_handle(const uint8_t* msg, int len) {
    if (len < 12 || rd16(msg) != (uint16_t)g_dns_wait_id) return;
    uint16_t flags = rd16(msg + 2);
    if (!(flags & 0x8000) || (flags & 0x7A0F)) return; // reject opcode, truncation, errors
    // B4: 捕获原始响应供 dns_client transport 回调
    if (len <= DNS_PACKET_MAX) {
        n_memcpy(g_dns_raw, msg, len);
        g_dns_raw_len = len;
        g_dns_raw_got = 1;
    }
    int questions = rd16(msg + 4), answers = rd16(msg + 6), off = 12;
    if (questions != 1) return;
    off = dns_skip_name(msg, len, off);
    if (off < 0 || off + 4 > len || rd16(msg + off) != 1 || rd16(msg + off + 2) != 1) return;
    off += 4;
    for (int i=0;i<answers;i++) {
        off = dns_skip_name(msg, len, off);
        if (off < 0 || off + 10 > len) return;
        int n = rd16(msg + off + 8);
        if (n > len - off - 10) return;
        if (rd16(msg + off) == 1 && rd16(msg + off + 2) == 1 && n == 4) {
            n_memcpy(g_dns_ip, msg + off + 10, 4); g_dns_got = 1; return;
        }
        off += 10 + n;
    }
}
// B4: DNS UDP 传输回调 — 供 dns_client_resolve 调用
static int net_dns_transport_real(const uint8_t* ns_ip, const uint8_t* query, int qlen,
                              uint8_t* response, int resp_cap, int timeout_ms) {
    if (!ns_ip || !query || qlen <= 0 || !response) return -1;
    uint16_t id = (uint16_t)((query[0] << 8) | query[1]);
    g_dns_wait_id = (int)id;
    g_dns_got = 0;
    g_dns_raw_got = 0;
    g_dns_raw_len = 0;
    n_memcpy(g_dns_expected_src, ns_ip, 4);
    g_dns_sport = (uint16_t)(0x4000 + (id & 0xFF));
    if (udp_send_ip(ns_ip, g_dns_sport, 53, query, qlen) != 0) {
        g_dns_sport = 0;
        return -1;
    }
    uint32_t t0 = get_ticks();
    while ((int)(get_ticks() - t0) < timeout_ms) {
        net_poll();
        if (g_dns_raw_got) break;
        sleep_ms(2);
    }
    g_dns_sport = 0;
    if (g_dns_raw_got && g_dns_raw_len > 0 && g_dns_raw_len <= resp_cap) {
        n_memcpy(response, g_dns_raw, g_dns_raw_len);
        return g_dns_raw_len;
    }
    return -1;
}

static int net_dns_transport(const uint8_t* ns_ip, const uint8_t* query, int qlen,
                              uint8_t* response, int resp_cap, int timeout_ms) {
    if (__sync_lock_test_and_set(&g_dns_transport_busy,1)) return -1;
    int r=net_dns_transport_real(ns_ip,query,qlen,response,resp_cap,timeout_ms);
    __sync_lock_release(&g_dns_transport_busy); return r;
}

static int net_dns_resolve_real(const char* host, uint8_t ip_out[4], int timeout_ms) {
    if (!host || !host[0] || !ip_out || !g_st.enabled) return -1;
    if (dns_parse_ip(host, ip_out) == 0) return 0;       // 已是点分 IP
    if (!net_has_adapter()) return -1;
    // 注: 不再以 g_st.dns==0 早返回 —— dns_client_init 已回退 8.8.8.8, 始终有可用 nameserver。
    // B4: 同步 DNS 服务器到 dns_client, 优先级:
    //     DHCP/静态多服务器 (g_st.dns_servers/dns_count) > 传统单服务器 g_st.dns > dns_client 自带 8.8.8.8
    if (g_st.dns_count > 0) {
        int c = g_st.dns_count;
        if (c > DNS_MAX_NAMESERVERS) c = DNS_MAX_NAMESERVERS;
        dns_set_nameservers((const uint8_t(*)[4])g_st.dns_servers, c);
    } else if (!ip_eq(g_st.dns, IP_ZERO)) {
        uint8_t single[1][4];
        n_memcpy(single[0], g_st.dns, 4);
        dns_set_nameservers((const uint8_t(*)[4])single, 1);
    }
    // B4: 调用 dns_client_resolve (带缓存 + 多 nameserver + A 查询)
    uint8_t ips[DNS_MAX_IPS][16];
    int     fam[DNS_MAX_IPS];
    int n = dns_client_resolve(host, DNS_AF_INET, ips, fam, DNS_MAX_IPS, timeout_ms);
    if (n > 0) {
        for (int i = 0; i < n; i++) {
            if (fam[i] == DNS_AF_INET) {
                n_memcpy(ip_out, ips[i], 4);
                return 0;
            }
        }
    }
    return -1;
}
int net_dns_resolve(const char* host, uint8_t ip_out[4], int timeout_ms) {
    if (__sync_lock_test_and_set(&g_dns_busy,1)) return -1;
    int r=net_dns_resolve_real(host,ip_out,timeout_ms);
    __sync_lock_release(&g_dns_busy); return r;
}

// ---------------- TCP (轮询, 单活跃连接模型) ----------------
#define TCP_RX_SZ 4096
#define NCONN     2
#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

typedef struct {
    int      in_use;
    uint32_t gen;               // P0B.4: 连接槽代次, 每次分配自增; 断网不清零
    uint8_t  dst[4];
    uint16_t sport, dport;
    uint32_t local_seq, remote_seq;
    int      state;             // 0 free / 1 syn_sent / 2 established / 3 ARP pending / 4 closed / -1 error
    int      error;
    uint32_t connect_tick;
    uint8_t  rx[TCP_RX_SZ];
    int      rx_head, rx_tail;
    int      advertised_window;
} tcp_conn_t;
static tcp_conn_t g_conn[NCONN];
static uint32_t g_tcp_gen_seq = 1;
static void tcp_reset_all(void) {
    // The caller owns its pointer until net_tcp_close(). Network loss invalidates
    // the connection, but must not make that same pointer name a new connection.
    // P0B.4: 代次保持不变, 上层据此识别"旧句柄"。
    for (int i=0;i<NCONN;i++) {
        g_conn[i].state=-1;
        g_conn[i].error=100; // ENETDOWN
        g_conn[i].rx_head=g_conn[i].rx_tail=0;
    }
}

static tcp_conn_t* tcp_get(void* conn) {
    for (int i=0;i<NCONN;i++)
        if (conn == &g_conn[i] && g_conn[i].in_use) return &g_conn[i];
    return 0;
}

static tcp_conn_t* tcp_alloc(void) {
    for (int i = 0; i < NCONN; i++) if (!g_conn[i].in_use) {
        tcp_conn_t* c = &g_conn[i];
        n_memset(c, 0, sizeof(*c)); c->in_use = 1; c->rx_head = 0; c->rx_tail = 0;
        c->gen = g_tcp_gen_seq++;          // P0B.4: 新连接获得新代次
        return c;
    }
    return 0;
}

// P0B.4: 查询连接槽当前代次 (0 = 无效句柄)。上层保存分配时快照, 读写前比对。
uint32_t net_tcp_generation(void* conn) {
    tcp_conn_t* c = tcp_get(conn);
    return c ? c->gen : 0;
}

// P0B.4: 连接是否仍有效 (未断网/未关闭)。断网后 state=-1 -> 失效。
int net_tcp_valid(void* conn) {
    tcp_conn_t* c = tcp_get(conn);
    return (c && c->state != -1) ? 1 : 0;
}
static int tcp_xmit(tcp_conn_t* c, uint8_t flags, const void* data, int len) {
    if (len < 0 || len > 1460) return -1;
    uint8_t g_tcpseg[1480], g_tcph[1492];
    uint8_t* h = g_tcpseg;
    wr16(h + 0, c->sport); wr16(h + 2, c->dport);
    h[4] = (uint8_t)(c->local_seq >> 24); h[5] = (uint8_t)(c->local_seq >> 16);
    h[6] = (uint8_t)(c->local_seq >> 8);  h[7] = (uint8_t)c->local_seq;
    h[8] = (uint8_t)(c->remote_seq >> 24); h[9]  = (uint8_t)(c->remote_seq >> 16);
    h[10] = (uint8_t)(c->remote_seq >> 8);  h[11] = (uint8_t)c->remote_seq;
    wr16(h + 12, (uint16_t)((5 << 12) | flags));        // data offset = 5
    int window=TCP_RX_SZ - 1 - ((c->rx_tail - c->rx_head + TCP_RX_SZ) % TCP_RX_SZ);
    wr16(h + 14, (uint16_t)window); wr16(h + 16, 0); wr16(h + 18, 0);
    if (data && len) n_memcpy(h + 20, data, len);
    // 校验和: 伪首部(源/目的IP + 0 + 协议 + TCP长度) + TCP段
    int po = 0;
    n_memcpy(g_tcph + po, g_st.ip, 4); po += 4;
    n_memcpy(g_tcph + po, c->dst, 4);    po += 4;
    g_tcph[po++] = 0; g_tcph[po++] = 6; wr16(g_tcph + po, (uint16_t)(20 + len)); po += 2;
    n_memcpy(g_tcph + po, h, 20 + len);  po += 20 + len;
    wr16(h + 16, csum16(g_tcph, po));
    int r = ip_send(c->dst, 6, h, 20 + len);
    if (r == 0) {
        c->advertised_window=window;
        if (flags & (TCP_SYN | TCP_FIN)) c->local_seq += 1;   // SYN/FIN 各占 1 序号
        c->local_seq += (uint32_t)len;
    }
    return r;
}
static void tcp_input(const uint8_t* srcip, const uint8_t* t, int tlen) {
    if (tlen < 20) return;
    uint16_t sport = rd16(t + 0), dport = rd16(t + 2);
    uint32_t seq = ((uint32_t)t[4] << 24) | ((uint32_t)t[5] << 16) | ((uint32_t)t[6] << 8) | t[7];
    uint16_t off_flags = rd16(t + 12);
    int doff = (off_flags >> 12) & 0xF; doff *= 4;
    uint8_t flags = (uint8_t)(off_flags & 0x1F);
    if (doff > tlen || doff < 20) return;
    int dlen = tlen - doff;
    const uint8_t* data = t + doff;
    tcp_conn_t* c = 0;
    for (int i = 0; i < NCONN; i++)
        if (g_conn[i].in_use && g_conn[i].state > 0 && g_conn[i].sport == dport && g_conn[i].dport == sport && ip_eq(g_conn[i].dst, srcip)) { c = &g_conn[i]; break; }
    if (!c) return;
    if (flags & TCP_RST) { c->error = c->state == 1 ? 111 : 104; c->state = -1; return; }
    if (c->state == 1) {                                  // SYN_SENT
        if ((flags & TCP_SYN) && (flags & TCP_ACK)) {
            uint32_t ack=((uint32_t)t[8]<<24)|((uint32_t)t[9]<<16)|((uint32_t)t[10]<<8)|t[11];
            if (ack != c->local_seq) return;
            c->remote_seq = seq + 1;
            c->state = 2;
            tcp_xmit(c, TCP_ACK, 0, 0);                   // 第三次握手 ACK
            if (dlen) {
                int space = TCP_RX_SZ - 1 - ((c->rx_tail - c->rx_head + TCP_RX_SZ) % TCP_RX_SZ);
                int tocopy = dlen < space ? dlen : space;
                for (int i = 0; i < tocopy; i++) { int nx = (c->rx_tail + 1) % TCP_RX_SZ; if (nx == c->rx_head) break; c->rx[c->rx_tail] = data[i]; c->rx_tail = nx; }
                c->remote_seq += (uint32_t)tocopy;
                tcp_xmit(c, TCP_ACK, 0, 0);
            }
            net_log("  <- 收到 SYN+ACK   -> 发送 ACK (ESTABLISHED)", NET_LOG_OK);
        }
        return;
    }
    if (c->state != 2 && c->state != 4) return;
    if (flags & TCP_RST) { c->state = -1; return; }
    if (seq != c->remote_seq) {
        int32_t overlap=(int32_t)(c->remote_seq-seq);
        if (overlap>0 && overlap<=dlen) { data+=overlap; dlen-=overlap; seq+=(uint32_t)overlap; }
        else { tcp_xmit(c,TCP_ACK,0,0); return; } // 重复/乱序 -> 重发当前 ACK
    }
    if (dlen) {
        int space = TCP_RX_SZ - 1 - ((c->rx_tail - c->rx_head + TCP_RX_SZ) % TCP_RX_SZ);
        int tocopy = dlen < space ? dlen : space;
        for (int i = 0; i < tocopy; i++) { int nx = (c->rx_tail + 1) % TCP_RX_SZ; if (nx == c->rx_head) break; c->rx[c->rx_tail] = data[i]; c->rx_tail = nx; }
        c->remote_seq += (uint32_t)tocopy;
    }
    if ((flags & TCP_FIN) && c->remote_seq == seq + (uint32_t)dlen) { c->remote_seq += 1; tcp_xmit(c, TCP_FIN | TCP_ACK, 0, 0); c->state = 4; }
    else if (dlen)      { tcp_xmit(c, TCP_ACK, 0, 0); }
}
int net_tcp_connect_start(const uint8_t dst[4], uint16_t port, void** out) {
    if (out) *out = 0;
    if (!out || !dst || !port || !g_st.enabled || ip_eq(g_st.ip,IP_ZERO)) return -1;
    tcp_conn_t* c = tcp_alloc(); if (!c) return -1;
    n_memcpy(c->dst, dst, 4); c->dport = port;
    c->sport = (uint16_t)(0x8000 + (get_ticks() & 0x0FFF));
    // Two connects can happen in the same timer tick, including after reset.
    // Keep owned connections on different local ports so their packets cannot
    // be mistaken for the replacement connection's handshake or response.
    for (int attempt=0;attempt<NCONN;attempt++) {
        int busy=0;
        for (int i=0;i<NCONN;i++)
            if (&g_conn[i]!=c && g_conn[i].in_use && g_conn[i].sport==c->sport) busy=1;
        if (!busy) break;
        c->sport = (uint16_t)(0x8000 | ((c->sport + 1) & 0x7fff));
    }
    c->local_seq = (uint32_t)get_ticks() ^ 0x12345678u;
    c->remote_seq = 0; c->state = 3;
    c->connect_tick = get_ticks();
    const uint8_t* hop = same_subnet(dst, g_st.ip, g_st.mask) ? dst : g_st.gw;
    uint8_t mac[6];
    if (ip_eq(hop, IP_ZERO)) { c->in_use=0; return -1; }
    if (arp_lookup(hop, mac) == 0) {
        c->state = 1;
        if (tcp_xmit(c, TCP_SYN, 0, 0) != 0) { c->in_use=0; return -1; }
    } else if (arp_send(1, hop, MAC_BCAST) != 0) { c->in_use=0; return -1; }
    *out = c;
    return 0;
}

static void tcp_tick(void) {
    for (int i=0;i<NCONN;i++) {
        tcp_conn_t* c = &g_conn[i];
        if (!c->in_use || (c->state != 1 && c->state != 3)) continue;
        if ((uint32_t)(get_ticks() - c->connect_tick) >= 5000) {
            c->error = 110; c->state = -1; continue;
        }
        if (c->state == 3) {
            const uint8_t* hop = same_subnet(c->dst, g_st.ip, g_st.mask) ? c->dst : g_st.gw;
            uint8_t mac[6];
            if (arp_lookup(hop, mac) == 0) {
                c->state = 1;
                if (tcp_xmit(c, TCP_SYN, 0, 0) != 0) { c->error = 101; c->state = -1; }
            }
        }
    }
}

int net_tcp_error(void* conn) {
    tcp_conn_t* c = tcp_get(conn);
    return c ? c->error : 107;
}

int net_tcp_poll(void* conn) {
    tcp_conn_t* c = tcp_get(conn);
    if (!c || c->state == -1 || !g_st.enabled) return 0x08 | 0x10;
    int ready = c->rx_head != c->rx_tail ? 0x01 : 0;
    if (c->state == 2) ready |= 0x04;
    if (c->state == 4) ready |= 0x01 | 0x10; // EOF remains readable after buffered data.
    return ready;
}

int net_tcp_local_address(void* conn, uint8_t ip[4], uint16_t* port) {
    tcp_conn_t* c = tcp_get(conn);
    if (!c || !ip || !port) return -1;
    n_memcpy(ip, g_st.ip, 4);
    *port = c->sport;
    return 0;
}

int net_tcp_connect(const uint8_t dst[4], uint16_t port, void** out, int timeout_ms) {
    if (net_tcp_connect_start(dst, port, out) != 0) return -1;
    tcp_conn_t* c = (tcp_conn_t*)*out;
    *out = 0;
    uint32_t t0 = get_ticks();
    while ((int)(get_ticks() - t0) < timeout_ms) {
        net_poll();
        if (c->state == 2) { *out = c; return 0; }
        if (c->state == -1) { c->in_use = 0; return -1; }
        sleep_ms(2);
    }
    c->in_use = 0; return -1;
}
int net_tcp_send(void* conn, const void* data, int len) {
    tcp_conn_t* c = tcp_get(conn);
    if (!c || c->state != 2 || !g_st.enabled || len < 0 || (!data && len)) return -1;
    int sent = 0;
    while (sent < len) {
        if (c->state != 2 || !g_st.enabled) break;
        int chunk = len - sent; if (chunk > 1400) chunk = 1400;
        if (tcp_xmit(c, TCP_PSH | TCP_ACK, (const uint8_t*)data + sent, chunk) != 0) break;
        sent += chunk;
        net_poll();
    }
    return sent ? sent : (len ? -1 : 0);
}
int net_tcp_recv(void* conn, void* buf, int cap, int timeout_ms) {
    tcp_conn_t* c = tcp_get(conn);
    if (!c || !buf || cap <= 0 || !g_st.enabled) return -1;
    uint32_t t0 = get_ticks();
    for (;;) {
        if (!c->in_use || c->state == -1 || !g_st.enabled) return -1;
        int avail = (c->rx_tail - c->rx_head + TCP_RX_SZ) % TCP_RX_SZ;
        if (avail > 0) {
            int n = avail < cap ? avail : cap;
            for (int i = 0; i < n; i++) { ((uint8_t*)buf)[i] = c->rx[c->rx_head]; c->rx_head = (c->rx_head + 1) % TCP_RX_SZ; }
            int window=TCP_RX_SZ-1-(avail-n);
            // 读走数据之后重开窗口；按至少 1KB 合并更新，避免逐字节 HTTP 头读取发 ACK 风暴。
            if (c->state==2 && (window-c->advertised_window>=1024 ||
                (window==TCP_RX_SZ-1 && c->advertised_window<(TCP_RX_SZ-1)/2)))
                tcp_xmit(c,TCP_ACK,0,0);
            return n;
        }
        if (c->state == 4) return 0;          // 对端已关闭
        if ((int)(get_ticks() - t0) >= timeout_ms) return -1;   // 超时
        net_poll(); sleep_ms(2);
    }
}
void net_tcp_close(void* conn) {
    tcp_conn_t* c = tcp_get(conn);
    if (!c) return;
    if (c->state == 2 && g_st.enabled) tcp_xmit(c, TCP_FIN | TCP_ACK, 0, 0);
    c->in_use = 0; c->state = 0;
    c->rx_head = c->rx_tail = 0;
}

// ---------------- HTTP / wget ----------------
static int starts_with(const char* s, const char* prefix) {
    while (*prefix) if (*s++ != *prefix++) return 0;
    return 1;
}
static int wget_parse_url(const char* url, char* host, int hc, char* path, int pc, int* port) {
    const char* p = url;
    if (!p || !*p) return -1;
    if (starts_with(p,"http://")) p += 7;
    else if (starts_with(p,"https://")) return -1;
    *port=80; int i=0;
    while (*p && *p!=':' && *p!='/' && *p!='?' && *p!='#') {
        if (*p<=32 || *p>=127 || *p=='@' || i>=hc-1) return -1;
        host[i++]=*p++;
    }
    host[i]=0; if (!i) return -1;
    if (*p==':') {
        p++; int v=0,n=0;
        while (*p>='0' && *p<='9') { if (++n>5) return -1; v=v*10+(*p++-'0'); }
        if (!n || v<1 || v>65535) return -1; *port=v;
    }
    if (*p && *p!='/' && *p!='?' && *p!='#') return -1;
    i=0; if (*p!='/') path[i++]='/';
    while (*p && *p!='#') { if (*p<=32 || *p>=127 || i>=pc-1) return -1; path[i++]=*p++; }
    path[i]=0; return 0;
}
static int ascii_prefix_ci(const char* s, const char* prefix) {
    while (*prefix) {
        char a=*s++,b=*prefix++;
        if (a>='A'&&a<='Z') a+=32;
        if (b>='A'&&b<='Z') b+=32;
        if (a!=b) return 0;
    }
    return 1;
}
#define HTTP_TOTAL_TIMEOUT_MS 20000u
static int http_remaining(uint32_t begun,int phase_limit) {
    uint32_t elapsed=get_ticks()-begun;
    if (elapsed>=HTTP_TOTAL_TIMEOUT_MS) return 0;
    int left=(int)(HTTP_TOTAL_TIMEOUT_MS-elapsed);
    return left<phase_limit ? left : phase_limit;
}
static int http_recv(void* conn,void* out,int count,uint32_t begun) {
    int timeout=http_remaining(begun,1500);
    if (!timeout) return -1;
    int n=net_tcp_recv(conn,out,count,timeout);
    return http_remaining(begun,1) ? n : -1;
}
static int http_line(void* conn, char* line, int cap,uint32_t begun) {
    int o=0; char c; uint32_t begin=get_ticks();
    for (;;) {
        if (get_ticks()-begin>5000 || http_recv(conn,&c,1,begun)!=1) return -1;
        if (c=='\n') { line[o]=0; return o; }
        if (c!='\r') { if (o>=cap-1) return -1; line[o++]=c; }
    }
}
static int http_read_exact(void* conn,char* out,int count,uint32_t begun) {
    int got=0; uint32_t begin=get_ticks();
    while (got<count) {
        if (get_ticks()-begin>10000) return -1;
        int n=http_recv(conn,out+got,count-got,begun);
        if (n<=0) return -1;
        got+=n;
    }
    return got;
}
static int http_read_body(void* conn, int chunked, int clen, char* out, int cap,uint32_t begun) {
    int body=0;
    if (chunked) {
        for (;;) {
            char line[128]; int n=http_line(conn,line,sizeof(line),begun);
            if (n<=0) return -1;
            int size=0,digits=0;
            for (int i=0;i<n && line[i]!=';';i++) {
                char c=line[i]; int d=c>='0'&&c<='9' ? c-'0' : c>='a'&&c<='f' ? c-'a'+10 : c>='A'&&c<='F' ? c-'A'+10 : -1;
                if (d<0 || size>0x07FFFFFF) return -1;
                size=size*16+d; digits++;
            }
            if (!digits || size>cap-body) return -1;
            if (!size) {
                for (int i=0;i<32;i++) { int n=http_line(conn,line,sizeof(line),begun); if (n<0) return -1; if (!n) return body; }
                return -1;
            }
            if (http_read_exact(conn,out+body,size,begun)<0) return -1;
            body+=size; char crlf[2];
            if (http_read_exact(conn,crlf,2,begun)<0 || crlf[0]!='\r' || crlf[1]!='\n') return -1;
        }
    }
    if (clen>=0) { if (clen>cap) return -1; return http_read_exact(conn,out,clen,begun); }
    for (;;) {
        char extra; int room=cap-body;
        int n=http_recv(conn,room ? out+body : &extra,room ? room : 1,begun);
        if (!n) return body;
        if (n<0 || !room) return -1;
        body+=n;
    }
}
static int net_wget_real(const char* url, char* out, int cap, int* offset) {
    uint32_t begun=get_ticks();
    char host[128],path[256],message[256]; int port;
    if (wget_parse_url(url,host,sizeof(host),path,sizeof(path),&port)) {
        net_log("无效地址；当前支持 http://，尚未实现 HTTPS。",NET_LOG_ERR); return -1;
    }
    uint8_t ip[4]; net_log("正在解析地址……",NET_LOG_INFO);
    if (net_dns_resolve(host,ip,3000) || !http_remaining(begun,1)) { net_log("域名解析失败或超时。",NET_LOG_ERR); return -1; }
    net_log("正在建立 TCP 连接……",NET_LOG_INFO);
    void* conn=0;
    if (net_tcp_connect(ip,(uint16_t)port,&conn,http_remaining(begun,5000))) { net_log("连接超时或被拒绝。",NET_LOG_ERR); return -1; }
    char request[512]; int n=0;
    text_add(request,sizeof(request),&n,"GET "); text_add(request,sizeof(request),&n,path);
    text_add(request,sizeof(request),&n," HTTP/1.1\r\nHost: "); text_add(request,sizeof(request),&n,host);
    if (port!=80) { text_add(request,sizeof(request),&n,":"); text_num(request,sizeof(request),&n,(uint32_t)port); }
    text_add(request,sizeof(request),&n,"\r\nUser-Agent: FSOS/0.3\r\nAccept: */*\r\nConnection: close\r\n\r\n");
    if (n>=sizeof(request)-1 || !http_remaining(begun,1) || net_tcp_send(conn,request,n)!=n) { net_tcp_close(conn); return -1; }
    char line[512]; int len=http_line(conn,line,sizeof(line),begun);
    if (len<12 || !(starts_with(line,"HTTP/1.1 ") || starts_with(line,"HTTP/1.0 ")) || line[9]!='2' || line[10]<'0'||line[10]>'9'||line[11]<'0'||line[11]>'9') {
        net_log("未收到成功的 HTTP 响应。",NET_LOG_ERR); net_tcp_close(conn); return -1;
    }
    net_log(line,NET_LOG_OK);
    int chunked=0,clen=-1,finished=0;
    for (int h=0;h<64;h++) {
        len=http_line(conn,line,sizeof(line),begun); if (len<0) break;
        if (!len) { finished=1; break; }
        if (ascii_prefix_ci(line,"Content-Length:")) {
            const char* p=line+15; while (*p==' ' || *p=='\t') p++;
            int v=0,digits=0;
            while (*p>='0'&&*p<='9') { if (v>(0x7FFFFFFF-9)/10) break; v=v*10+(*p++-'0'); digits++; }
            while (*p==' ' || *p=='\t') p++;
            if (!digits || *p || (clen>=0 && clen!=v)) break; clen=v;
        } else if (ascii_prefix_ci(line,"Transfer-Encoding:")) {
            const char* p=line+18; while (*p==' ' || *p=='\t') p++;
            if (!ascii_prefix_ci(p,"chunked") || (p[7] && p[7]!=' ' && p[7]!='\t')) break;
            chunked=1;
        }
    }
    int body=finished ? http_read_body(conn,chunked,clen,out,cap,begun) : -1;
    net_tcp_close(conn);
    if (body<0) { net_log("响应超时、不完整或超过保存容量，下载失败。",NET_LOG_ERR); return -1; }
    if (offset) *offset=0;
    int o=0; ls_a(message,&o,"下载完成："); ls_i(message,&o,body); ls_a(message,&o," 字节"); message[o]=0;
    net_log(message,NET_LOG_OK); return body;
}
int net_wget(const char* url,char* out,int cap,int* offset,net_log_fn log) {
    if (offset) *offset=0;
    if (!url || !out || cap<=0) return -1;
    if (__sync_lock_test_and_set(&g_wget_busy,1)) return -1;
    g_net_log=log; int r=-1;
    if (!net_has_adapter()) net_log("未检测到受支持的网络适配器。",NET_LOG_ERR);
    else if (!g_st.enabled) net_log("网络已关闭，请先在设置中启用。",NET_LOG_ERR);
    else if (!g_st.link_up) net_log("网络链路未连接。",NET_LOG_ERR);
    else if (ip_eq(g_st.ip,IP_ZERO)) net_log("尚未获取 IP 地址，请等待或重新申请 DHCP。",NET_LOG_ERR);
    else r=net_wget_real(url,out,cap,offset);
    g_net_log=0; __sync_lock_release(&g_wget_busy); return r;
}

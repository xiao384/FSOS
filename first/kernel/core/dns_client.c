// dns_client.c - DNS 客户端模块实现 (B4 P4-DNS)
//
// RFC 1035 报文构造与解析 + TTL 缓存 + 多 nameserver 轮询。
// 纯逻辑模块: 报文构造/解析不依赖网络栈; 实际 UDP 收发由 net.c 负责。
#include "dns_client.h"
#include <string.h>

// 解耦依赖 (不 include idt.h/vfs.h, 避免与 stdio.h 的 off_t 冲突)
extern uint32_t get_ticks(void);
extern int      vfs_open(const char* cwd, const char* path, int flags, int mode);
extern int64_t  vfs_read(int ofd, void* buf, uint64_t len);
extern int      vfs_close(int ofd);

// ---- 静态状态 ----
static dns_cache_entry_t g_dc_cache[DNS_CACHE_SIZE];
static uint8_t  g_dc_nameservers[DNS_MAX_NAMESERVERS][4];
static int      g_dc_ns_count = 0;
static dns_transport_fn g_dc_transport = 0;

// ---- 小工具 ----
static void dc_memcpy(void* d, const void* s, int n) {
    uint8_t* a = (uint8_t*)d; const uint8_t* b = (const uint8_t*)s;
    for (int i = 0; i < n; i++) a[i] = b[i];
}

static int dc_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static uint16_t dc_rd16(const uint8_t* p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}
static void dc_wr16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v;
}

// ---- DNS 查询报文构造 (RFC 1035 §4.1) ----
int dns_build_query(uint8_t* buf, int size, uint16_t id,
                    const char* host, uint16_t qtype) {
    if (!buf || !host || !host[0] || size < 17) return -1;
    // Header (12 bytes)
    dc_wr16(buf + 0, id);
    dc_wr16(buf + 2, 0x0100);   // flags: RD=1
    dc_wr16(buf + 4, 1);        // QDCOUNT = 1
    dc_wr16(buf + 6, 0);
    dc_wr16(buf + 8, 0);
    dc_wr16(buf + 10, 0);
    int o = 12;
    // Question: QNAME (length-prefixed labels)
    const char* p = host;
    while (*p) {
        const char* qp = p;
        while (*qp && *qp != '.') qp++;
        int lab = (int)(qp - p);
        if (lab <= 0 || lab > 63 || o + 1 + lab + 5 > size) return -1;
        buf[o++] = (uint8_t)lab;
        for (int i = 0; i < lab; i++) buf[o++] = (uint8_t)p[i];
        p = (*qp) ? qp + 1 : qp;
    }
    buf[o++] = 0;                       // 根标签终止
    dc_wr16(buf + o, qtype);  o += 2;  // QTYPE
    dc_wr16(buf + o, DNS_CLASS_IN); o += 2; // QCLASS = IN
    return o;
}

// ---- 跳过域名 (处理压缩指针, RFC 1035 §4.1.4) ----
static int dc_skip_name(const uint8_t* msg, int len, int off) {
    int labels = 0;
    while (off < len && ++labels <= 128) {
        int n = msg[off++];
        if (!n) return off;                     // 根标签
        if ((n & 0xC0) == 0xC0) {               // 压缩指针
            if (off >= len) return -1;
            return off + 1;
        }
        if (n > 63 || n > len - off) return -1; // 非法标签
        off += n;
    }
    return -1;
}

// ---- DNS 响应报文解析 (RFC 1035 §4.1) ----
int dns_parse_response(const uint8_t* msg, int len, uint16_t expected_id,
                        uint16_t expected_qtype,
                        uint8_t ips_out[][16], int* ip_family, int max_ips,
                        uint32_t* ttl_out) {
    if (!msg || len < 12 || max_ips <= 0) return -1;
    // Header 校验
    if (dc_rd16(msg) != expected_id) return -1;  // ID 不匹配
    uint16_t flags = dc_rd16(msg + 2);
    if (!(flags & 0x8000)) return -1;            // QR 必须为 1 (响应)
    if (flags & 0x7A0F) return -1;               // opcode/TC/rcode 必须为 0
    int questions = dc_rd16(msg + 4);
    int answers   = dc_rd16(msg + 6);
    if (questions < 1) return -1;

    int off = 12;
    // 跳过 question 段
    for (int i = 0; i < questions; i++) {
        off = dc_skip_name(msg, len, off);
        if (off < 0 || off + 4 > len) return -1;
        off += 4;  // QTYPE + QCLASS
    }

    // 解析 answer 段
    int count = 0;
    uint32_t best_ttl = 0xFFFFFFFFu;
    for (int i = 0; i < answers && count < max_ips; i++) {
        off = dc_skip_name(msg, len, off);
        if (off < 0 || off + 10 > len) return -1;
        uint16_t type  = dc_rd16(msg + off);
        uint16_t cls   = dc_rd16(msg + off + 2);
        uint32_t ttl   = ((uint32_t)msg[off+4] << 24) | ((uint32_t)msg[off+5] << 16) |
                         ((uint32_t)msg[off+6] << 8)  | (uint32_t)msg[off+7];
        int rdlen = dc_rd16(msg + off + 8);
        if (rdlen < 0 || rdlen > len - off - 10) return -1;

        if (cls == DNS_CLASS_IN && type == expected_qtype) {
            if (type == DNS_TYPE_A && rdlen == 4) {
                dc_memcpy(ips_out[count], msg + off + 10, 4);
                for (int j = 4; j < 16; j++) ips_out[count][j] = 0;
                ip_family[count] = DNS_AF_INET;
                count++;
                if (ttl < best_ttl) best_ttl = ttl;
            } else if (type == DNS_TYPE_AAAA && rdlen == 16) {
                dc_memcpy(ips_out[count], msg + off + 10, 16);
                ip_family[count] = DNS_AF_INET6;
                count++;
                if (ttl < best_ttl) best_ttl = ttl;
            }
        }
        off += 10 + rdlen;
    }

    if (count == 0) return -1;
    if (ttl_out) *ttl_out = best_ttl;
    return count;
}

// ---- TTL 缓存 ----
void dns_cache_reset(void) {
    memset(g_dc_cache, 0, sizeof(g_dc_cache));
}

int dns_cache_lookup(const char* host, int family,
                      uint8_t ips[][16], int* ip_family, int max) {
    if (!host || !host[0] || max <= 0) return -1;
    uint32_t now = get_ticks();
    for (int i = 0; i < DNS_CACHE_SIZE; i++) {
        if (!g_dc_cache[i].in_use) continue;
        if (dc_strcmp(g_dc_cache[i].host, host) != 0) continue;
        if (now >= g_dc_cache[i].expire_tick) {       // TTL 过期
            g_dc_cache[i].in_use = 0;
            return -1;
        }
        g_dc_cache[i].last_used_tick = now;
        int n = g_dc_cache[i].ip_count;
        if (n > max) n = max;
        for (int j = 0; j < n; j++) {
            dc_memcpy(ips[j], g_dc_cache[i].ips[j], 16);
            ip_family[j] = g_dc_cache[i].ip_family[j];
        }
        // 按 family 过滤
        if (family == DNS_AF_UNSPEC) return n;
        int filtered = 0;
        for (int j = 0; j < n; j++) {
            if (g_dc_cache[i].ip_family[j] == family) {
                dc_memcpy(ips[filtered], g_dc_cache[i].ips[j], 16);
                ip_family[filtered] = g_dc_cache[i].ip_family[j];
                filtered++;
            }
        }
        return filtered > 0 ? filtered : -1;
    }
    return -1;
}

void dns_cache_insert(const char* host, const uint8_t ips[][16],
                      const int* ip_family, int ip_count, uint32_t ttl) {
    if (!host || !host[0] || ip_count <= 0 || ip_count > DNS_MAX_IPS) return;
    uint32_t now = get_ticks();
    // 查找已有条目或空闲槽
    int slot = -1, lru = 0;
    uint32_t oldest = 0xFFFFFFFFu;
    for (int i = 0; i < DNS_CACHE_SIZE; i++) {
        if (g_dc_cache[i].in_use && dc_strcmp(g_dc_cache[i].host, host) == 0) {
            slot = i; break;
        }
        if (!g_dc_cache[i].in_use) { slot = i; break; }
        if (g_dc_cache[i].last_used_tick < oldest) {
            oldest = g_dc_cache[i].last_used_tick;
            lru = i;
        }
    }
    if (slot < 0) slot = lru;  // LRU 替换
    dns_cache_entry_t* e = &g_dc_cache[slot];
    memset(e, 0, sizeof(*e));
    strncpy(e->host, host, DNS_HOST_MAX - 1);
    e->host[DNS_HOST_MAX - 1] = 0;
    for (int j = 0; j < ip_count; j++) {
        dc_memcpy(e->ips[j], ips[j], 16);
        e->ip_family[j] = ip_family[j];
    }
    e->ip_count = ip_count;
    e->expire_tick = now + ttl * 1000u;   // TTL 秒 → 毫秒
    e->last_used_tick = now;
    e->in_use = 1;
}

void dns_client_cache_flush(void) {
    dns_cache_reset();
}

// ---- nameserver 管理 ----
void dns_set_nameservers(const uint8_t ns[][4], int count) {
    g_dc_ns_count = 0;
    if (count > DNS_MAX_NAMESERVERS) count = DNS_MAX_NAMESERVERS;
    for (int i = 0; i < count; i++) {
        dc_memcpy(g_dc_nameservers[i], ns[i], 4);
        g_dc_ns_count++;
    }
}

int dns_get_nameservers(uint8_t ns_out[][4], int max) {
    int n = g_dc_ns_count;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) dc_memcpy(ns_out[i], g_dc_nameservers[i], 4);
    return g_dc_ns_count;
}

// ---- /etc/resolv.conf 解析 ----
// 格式: "nameserver 8.8.8.8\nnameserver 1.1.1.1\n"
int dns_parse_resolv_conf(const char* text) {
    if (!text) return 0;
    g_dc_ns_count = 0;
    const char* p = text;
    while (*p && g_dc_ns_count < DNS_MAX_NAMESERVERS) {
        // 跳过空白和行首
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        // 检查 "nameserver" 前缀
        const char* kw = "nameserver";
        int match = 1;
        for (int i = 0; kw[i]; i++) {
            if (p[i] != kw[i]) { match = 0; break; }
        }
        if (match) {
            p += 10;  // skip "nameserver"
            while (*p == ' ' || *p == '\t') p++;
            // 解析 IP
            int v[4], idx = 0, cur = 0, dig = 0;
            uint8_t ip[4] = {0};
            int ok = 1;
            while (*p && *p != '\n' && *p != '\r' && *p != ' ' && *p != '\t') {
                if (*p >= '0' && *p <= '9') {
                    cur = cur * 10 + (*p - '0'); dig = 1;
                    if (cur > 255) { ok = 0; break; }
                } else if (*p == '.') {
                    if (!dig || idx >= 3) { ok = 0; break; }
                    ip[idx++] = (uint8_t)cur; cur = 0; dig = 0;
                } else { ok = 0; break; }
                p++;
            }
            if (ok && dig && idx == 3) {
                ip[3] = (uint8_t)cur;
                dc_memcpy(g_dc_nameservers[g_dc_ns_count], ip, 4);
                g_dc_ns_count++;
            }
        }
        // 跳到行尾
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return g_dc_ns_count;
}

// ---- 初始化: 读取 /etc/resolv.conf, 回退 8.8.8.8 ----
void dns_client_init(void) {
    dns_cache_reset();
    g_dc_ns_count = 0;
    // 尝试读取 /etc/resolv.conf
    int ofd = vfs_open("/", "/etc/resolv.conf", 0, 0);
    if (ofd >= 0) {
        char buf[512];
        int64_t n = vfs_read(ofd, buf, sizeof(buf) - 1);
        vfs_close(ofd);
        if (n > 0) {
            buf[n] = 0;
            dns_parse_resolv_conf(buf);
        }
    }
    // 回退默认 8.8.8.8
    if (g_dc_ns_count == 0) {
        g_dc_nameservers[0][0] = 8;
        g_dc_nameservers[0][1] = 8;
        g_dc_nameservers[0][2] = 8;
        g_dc_nameservers[0][3] = 8;
        g_dc_ns_count = 1;
    }
}

void dns_client_set_transport(dns_transport_fn fn) {
    g_dc_transport = fn;
}

// 单次查询: 向一个 nameserver 发送指定 qtype 的查询, 返回 IP 数或 -1
static int dc_query_one(const uint8_t* ns_ip, const char* host, uint16_t qtype,
                         uint8_t ips[][16], int* ip_family, int max,
                         uint32_t* ttl_out, int timeout_ms) {
    if (!g_dc_transport) return -1;
    uint8_t query[DNS_PACKET_MAX];
    uint16_t id = (uint16_t)(get_ticks() & 0xFFFF);
    int qlen = dns_build_query(query, sizeof(query), id, host, qtype);
    if (qlen < 0) return -1;
    uint8_t resp[DNS_PACKET_MAX];
    int rlen = g_dc_transport(ns_ip, query, qlen, resp, sizeof(resp), timeout_ms);
    if (rlen <= 0) return -1;
    return dns_parse_response(resp, rlen, id, qtype, ips, ip_family, max, ttl_out);
}

// ---- 高级解析: 缓存 → 多 nameserver 轮询 → A+AAAA 双栈 ----
int dns_client_resolve(const char* host, int family,
                         uint8_t ips[][16], int* ip_family, int max,
                         int timeout_ms) {
    if (!host || !host[0] || !ips || !ip_family || max <= 0) return DNS_EAI_NODATA;

    // 1. 查缓存
    int n = dns_cache_lookup(host, family, ips, ip_family, max);
    if (n > 0) return n;

    // 2. 多 nameserver 轮询
    uint8_t result_ips[DNS_MAX_IPS][16];
    int     result_fam[DNS_MAX_IPS];
    int     result_count = 0;
    uint32_t best_ttl = 0xFFFFFFFFu;
    int per_ns_timeout = DNS_QUERY_TIMEOUT_MS;
    if (g_dc_ns_count > 0 && timeout_ms > 0) {
        int total = timeout_ms;
        if (per_ns_timeout * g_dc_ns_count > total)
            per_ns_timeout = total / g_dc_ns_count;
        if (per_ns_timeout < 100) per_ns_timeout = 100;
    }

    for (int ns_i = 0; ns_i < g_dc_ns_count && result_count < max; ns_i++) {
        // A 查询 (AF_UNSPEC 或 AF_INET)
        if (family == DNS_AF_UNSPEC || family == DNS_AF_INET) {
            uint8_t a_ips[DNS_MAX_IPS][16];
            int     a_fam[DNS_MAX_IPS];
            uint32_t ttl;
            int cnt = dc_query_one(g_dc_nameservers[ns_i], host, DNS_TYPE_A,
                                   a_ips, a_fam, DNS_MAX_IPS, &ttl, per_ns_timeout);
            if (cnt > 0) {
                for (int j = 0; j < cnt && result_count < DNS_MAX_IPS; j++) {
                    dc_memcpy(result_ips[result_count], a_ips[j], 16);
                    result_fam[result_count] = a_fam[j];
                    result_count++;
                }
                if (ttl < best_ttl) best_ttl = ttl;
            }
        }
        // AAAA 查询 (AF_UNSPEC 或 AF_INET6)
        if (family == DNS_AF_UNSPEC || family == DNS_AF_INET6) {
            uint8_t aaaa_ips[DNS_MAX_IPS][16];
            int     aaaa_fam[DNS_MAX_IPS];
            uint32_t ttl;
            int cnt = dc_query_one(g_dc_nameservers[ns_i], host, DNS_TYPE_AAAA,
                                   aaaa_ips, aaaa_fam, DNS_MAX_IPS, &ttl, per_ns_timeout);
            if (cnt > 0) {
                for (int j = 0; j < cnt && result_count < DNS_MAX_IPS; j++) {
                    dc_memcpy(result_ips[result_count], aaaa_ips[j], 16);
                    result_fam[result_count] = aaaa_fam[j];
                    result_count++;
                }
                if (ttl < best_ttl) best_ttl = ttl;
            }
        }
        if (result_count > 0) break;  // 成功, 不再尝试下一个 nameserver
    }

    if (result_count == 0) return DNS_EAI_NODATA;

    // 3. 写缓存
    if (best_ttl != 0xFFFFFFFFu)
        dns_cache_insert(host, (const uint8_t(*)[16])result_ips,
                         result_fam, result_count, best_ttl);

    // 4. 按 family 过滤并输出
    int out_count = 0;
    for (int j = 0; j < result_count && out_count < max; j++) {
        if (family == DNS_AF_UNSPEC || result_fam[j] == family) {
            dc_memcpy(ips[out_count], result_ips[j], 16);
            ip_family[out_count] = result_fam[j];
            out_count++;
        }
    }
    return out_count > 0 ? out_count : DNS_EAI_NODATA;
}
"""B4-T3: DNS TTL 缓存与 A+AAAA 双栈单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUBS = r'''
#include <stdint.h>
#include <string.h>
static uint32_t g_dc_ticks = 0;
uint32_t get_ticks(void) { return g_dc_ticks; }
int vfs_open(const char* c, const char* p, int f, int m) { (void)c;(void)p;(void)f;(void)m; return -1; }
int64_t vfs_read(int ofd, void* buf, uint64_t len) { (void)ofd;(void)buf;(void)len; return 0; }
int vfs_close(int ofd) { (void)ofd; return 0; }
// transport mock: 构造 A/AAAA 响应
static int g_transport_calls = 0;
static unsigned char g_mock_ipv4[4] = {93,184,216,34};
static unsigned char g_mock_ipv6[16] = {0x26,0x10,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
static int g_mock_a_ok = 1;
static int g_mock_aaaa_ok = 1;
static int mock_transport(const uint8_t* ns, const uint8_t* q, int ql,
                          uint8_t* r, int rc, int to) {
    (void)ns;(void)rc;(void)to;
    g_transport_calls++;
    uint16_t id=(q[0]<<8)|q[1];
    memcpy(r,q,ql);
    r[2]=0x81; r[3]=0x80; r[6]=0; r[7]=1;
    int o=ql; r[o++]=0xC0; r[o++]=12;
    // 判断查询类型
    int qoff = 12;
    while (qoff < ql && q[qoff]) { if ((q[qoff]&0xC0)==0xC0) { qoff+=2; break; } qoff += q[qoff]+1; }
    if (!q[qoff]) qoff++;
    uint16_t qtype = (q[qoff]<<8)|q[qoff+1];
    if (qtype == DNS_TYPE_A && g_mock_a_ok) {
        r[o++]=0; r[o++]=DNS_TYPE_A; r[o++]=0; r[o++]=DNS_CLASS_IN;
        r[o++]=0; r[o++]=0; r[o++]=0; r[o++]=30;
        r[o++]=0; r[o++]=4; memcpy(r+o, g_mock_ipv4, 4); o+=4;
    } else if (qtype == DNS_TYPE_AAAA && g_mock_aaaa_ok) {
        r[o++]=0; r[o++]=DNS_TYPE_AAAA; r[o++]=0; r[o++]=DNS_CLASS_IN;
        r[o++]=0; r[o++]=0; r[o++]=0; r[o++]=60;
        r[o++]=0; r[o++]=16; memcpy(r+o, g_mock_ipv6, 16); o+=16;
    } else {
        r[6]=0; r[7]=0;  // 无答案
    }
    return o;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDnsCache(unittest.TestCase):
    def test_second_resolve_hits_cache(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_dc_ticks = 1000;
    g_transport_calls = 0;
    unsigned char ips[8][16]; int fam[8];
    int n1 = dns_client_resolve("cached.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n1 == 1);
    int calls_after_first = g_transport_calls;
    // 第二次应命中缓存, 不调用 transport
    g_dc_ticks = 1100;
    int n2 = dns_client_resolve("cached.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n2 == 1);
    assert(g_transport_calls == calls_after_first);  // 无新 transport 调用
    return 0;
}
''', [], stub_gfx=True)

    def test_ttl_expiry_triggers_requery(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_dc_ticks = 1000;
    g_transport_calls = 0;
    unsigned char ips[8][16]; int fam[8];
    int n1 = dns_client_resolve("expire.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n1 == 1);
    int calls_after_first = g_transport_calls;
    // TTL=30s, 31s 后过期
    g_dc_ticks = 1000 + 31000;
    int n2 = dns_client_resolve("expire.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n2 == 1);
    assert(g_transport_calls > calls_after_first);  // 重新查询
    return 0;
}
''', [], stub_gfx=True)

    def test_a_aaaa_dual_stack_unspec(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_mock_a_ok = 1; g_mock_aaaa_ok = 1;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("dual.com", DNS_AF_UNSPEC, ips, fam, 8, 4000);
    assert(n == 2);  // A + AAAA
    int has_v4 = 0, has_v6 = 0;
    for (int i = 0; i < n; i++) {
        if (fam[i] == DNS_AF_INET) has_v4 = 1;
        if (fam[i] == DNS_AF_INET6) has_v6 = 1;
    }
    assert(has_v4 && has_v6);
    return 0;
}
''', [], stub_gfx=True)

    def test_a_only_when_aaaa_fails(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_mock_a_ok = 1; g_mock_aaaa_ok = 0;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("aonly.com", DNS_AF_UNSPEC, ips, fam, 8, 4000);
    assert(n == 1 && fam[0] == DNS_AF_INET);
    return 0;
}
''', [], stub_gfx=True)

    def test_aaaa_only_when_a_fails(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_mock_a_ok = 0; g_mock_aaaa_ok = 1;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("aaaaonly.com", DNS_AF_UNSPEC, ips, fam, 8, 4000);
    assert(n == 1 && fam[0] == DNS_AF_INET6);
    return 0;
}
''', [], stub_gfx=True)

    def test_family_filter_inet(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_mock_a_ok = 1; g_mock_aaaa_ok = 1;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("filter.com", DNS_AF_INET, ips, fam, 8, 4000);
    assert(n == 1 && fam[0] == DNS_AF_INET);
    return 0;
}
''', [], stub_gfx=True)

    def test_family_filter_inet6(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_mock_a_ok = 1; g_mock_aaaa_ok = 1;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("filter6.com", DNS_AF_INET6, ips, fam, 8, 4000);
    assert(n == 1 && fam[0] == DNS_AF_INET6);
    return 0;
}
''', [], stub_gfx=True)

    def test_cache_flush_clears_entries(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_dc_ticks = 1000;
    unsigned char ips[8][16]; int fam[8];
    dns_client_resolve("flush.com", DNS_AF_INET, ips, fam, 8, 2000);
    int calls_before = g_transport_calls;
    // 清空缓存后应重新查询
    dns_client_cache_flush();
    g_dc_ticks = 1100;
    dns_client_resolve("flush.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(g_transport_calls > calls_before);
    return 0;
}
''', [], stub_gfx=True)

    def test_no_dns_hijack_faithful_response(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    // 设置特定的 IP, 验证返回值忠实
    g_mock_ipv4[0]=203; g_mock_ipv4[1]=0; g_mock_ipv4[2]=113; g_mock_ipv4[3]=1;
    g_mock_a_ok=1; g_mock_aaaa_ok=0;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("hijack.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n == 1);
    // 忠实返回 nameserver 响应的 IP, 不注入虚假 IP
    assert(ips[0][0]==203 && ips[0][1]==0 && ips[0][2]==113 && ips[0][3]==1);
    return 0;
}
''', [], stub_gfx=True)

    def test_cache_shared_across_family_queries(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    dns_client_set_transport(mock_transport);
    g_mock_a_ok=1; g_mock_aaaa_ok=1;
    g_dc_ticks = 1000;
    unsigned char ips[8][16]; int fam[8];
    // 第一次: AF_UNSPEC 查询, 缓存 A+AAAA
    int n1 = dns_client_resolve("shared.com", DNS_AF_UNSPEC, ips, fam, 8, 4000);
    assert(n1 == 2);
    int calls_after = g_transport_calls;
    // 第二次: AF_INET 查询应命中缓存
    g_dc_ticks = 1100;
    int n2 = dns_client_resolve("shared.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n2 == 1 && fam[0] == DNS_AF_INET);
    assert(g_transport_calls == calls_after);  // 缓存命中
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
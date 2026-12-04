"""B4-T2: /etc/resolv.conf 解析与多 nameserver 轮询单元测试."""
import shutil
import unittest

from test_gui_framework import run_c


STUBS = r'''
#include <stdint.h>
#include <string.h>
static uint32_t g_dc_ticks = 0;
uint32_t get_ticks(void) { return g_dc_ticks; }
// VFS stubs
static int g_vfs_open_ret = -1;
static const char* g_vfs_content = "";
static int g_vfs_open_calls = 0;
int vfs_open(const char* cwd, const char* path, int flags, int mode) {
    (void)cwd; (void)flags; (void)mode;
    g_vfs_open_calls++;
    if (strcmp(path, "/etc/resolv.conf") == 0) return g_vfs_open_ret;
    return -1;
}
int64_t vfs_read(int ofd, void* buf, uint64_t len) {
    (void)ofd;
    if (len > strlen(g_vfs_content)) len = strlen(g_vfs_content);
    memcpy(buf, g_vfs_content, (size_t)len);
    return (int64_t)len;
}
int vfs_close(int ofd) { (void)ofd; return 0; }
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDnsResolv(unittest.TestCase):
    def test_init_fallback_when_no_resolv_conf(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    g_vfs_open_ret = -1;  // resolv.conf 不存在
    dns_client_init();
    unsigned char ns[3][4];
    int n = dns_get_nameservers(ns, 3);
    assert(n == 1);
    assert(ns[0][0]==8 && ns[0][1]==8 && ns[0][2]==8 && ns[0][3]==8);
    return 0;
}
''', [], stub_gfx=True)

    def test_init_reads_resolv_conf(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    g_vfs_open_ret = 5;  // 模拟 fd
    g_vfs_content = "nameserver 10.0.0.1\nnameserver 10.0.0.2\n";
    dns_client_init();
    unsigned char ns[3][4];
    int n = dns_get_nameservers(ns, 3);
    assert(n == 2);
    assert(ns[0][0]==10 && ns[0][1]==0 && ns[0][2]==0 && ns[0][3]==1);
    assert(ns[1][0]==10 && ns[1][1]==0 && ns[1][2]==0 && ns[1][3]==2);
    return 0;
}
''', [], stub_gfx=True)

    def test_init_empty_resolv_conf_falls_back(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    g_vfs_open_ret = 5;
    g_vfs_content = "# only comments\nsearch local\n";
    dns_client_init();
    unsigned char ns[3][4];
    int n = dns_get_nameservers(ns, 3);
    assert(n == 1);
    assert(ns[0][0]==8 && ns[0][3]==8);  // 回退 8.8.8.8
    return 0;
}
''', [], stub_gfx=True)

    def test_multi_nameserver_polling_first_fails(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
// mock transport: 第一个 nameserver 超时, 第二个成功
static int g_ns_fail_idx = 0;
static int g_ns_call_count = 0;
static int mock_transport(const uint8_t* ns_ip, const uint8_t* query, int qlen,
                          uint8_t* response, int resp_cap, int timeout_ms) {
    (void)query; (void)qlen; (void)resp_cap; (void)timeout_ms;
    g_ns_call_count++;
    if (g_ns_call_count <= g_ns_fail_idx) return -1;  // 模拟失败
    // 构造 A 响应
    uint16_t id = (query[0]<<8)|query[1];
    memcpy(response, query, qlen);
    response[2]=0x81; response[3]=0x80;
    response[6]=0; response[7]=1;
    int o=qlen;
    response[o++]=0xC0; response[o++]=12;
    response[o++]=0; response[o++]=DNS_TYPE_A;
    response[o++]=0; response[o++]=DNS_CLASS_IN;
    response[o++]=0; response[o++]=0; response[o++]=0; response[o++]=30;
    response[o++]=0; response[o++]=4;
    response[o++]=ns_ip[0]; response[o++]=ns_ip[1]; response[o++]=ns_ip[2]; response[o++]=ns_ip[3];
    return o;
}
int main(void){
    dns_cache_reset();
    unsigned char ns[2][4]={{10,0,0,1},{10,0,0,2}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 2);
    dns_client_set_transport(mock_transport);
    g_ns_fail_idx = 1;  // 第一个失败
    g_ns_call_count = 0;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("example.com", DNS_AF_INET, ips, fam, 8, 4000);
    assert(n == 1);
    assert(fam[0] == DNS_AF_INET);
    assert(ips[0][0]==10 && ips[0][1]==0 && ips[0][2]==0 && ips[0][3]==2);
    assert(g_ns_call_count == 2);  // 第一个失败后尝试第二个
    return 0;
}
''', [], stub_gfx=True)

    def test_all_nameservers_fail_returns_nodata(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
static int mock_fail(const uint8_t* ns, const uint8_t* q, int ql,
                     uint8_t* r, int rc, int to) {
    (void)ns;(void)q;(void)ql;(void)r;(void)rc;(void)to; return -1;
}
int main(void){
    dns_cache_reset();
    unsigned char ns[3][4]={{8,8,8,8},{1,1,1,1},{9,9,9,9}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 3);
    dns_client_set_transport(mock_fail);
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("noexist.com", DNS_AF_INET, ips, fam, 8, 6000);
    assert(n == DNS_EAI_NODATA);
    return 0;
}
''', [], stub_gfx=True)

    def test_no_transport_returns_nodata(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ns[1][4]={{8,8,8,8}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 1);
    // 不设置 transport
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("example.com", DNS_AF_INET, ips, fam, 8, 2000);
    assert(n == DNS_EAI_NODATA);
    return 0;
}
''', [], stub_gfx=True)

    def test_first_nameserver_succeeds_no_retry(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
static int g_calls = 0;
static int mock_ok(const uint8_t* ns, const uint8_t* q, int ql,
                   uint8_t* r, int rc, int to) {
    (void)ns;(void)ql;(void)rc;(void)to;
    g_calls++;
    uint16_t id=(q[0]<<8)|q[1];
    memcpy(r,q,ql);
    r[2]=0x81; r[3]=0x80; r[6]=0; r[7]=1;
    int o=ql; r[o++]=0xC0; r[o++]=12;
    r[o++]=0; r[o++]=DNS_TYPE_A; r[o++]=0; r[o++]=DNS_CLASS_IN;
    r[o++]=0; r[o++]=0; r[o++]=0; r[o++]=60;
    r[o++]=0; r[o++]=4; r[o++]=1; r[o++]=2; r[o++]=3; r[o++]=4;
    return o;
}
int main(void){
    dns_cache_reset();
    unsigned char ns[3][4]={{8,8,8,8},{1,1,1,1},{9,9,9,9}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 3);
    dns_client_set_transport(mock_ok);
    g_calls = 0;
    unsigned char ips[8][16]; int fam[8];
    int n = dns_client_resolve("ok.com", DNS_AF_INET, ips, fam, 8, 6000);
    assert(n == 1 && g_calls == 1);  // 第一个成功, 不尝试其他
    return 0;
}
''', [], stub_gfx=True)

    def test_per_ns_timeout_divided(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
static int g_last_timeout = 0;
static int mock_record_to(const uint8_t* ns, const uint8_t* q, int ql,
                          uint8_t* r, int rc, int to) {
    (void)ns;(void)q;(void)ql;(void)r;(void)rc;
    g_last_timeout = to;
    return -1;
}
int main(void){
    dns_cache_reset();
    unsigned char ns[3][4]={{8,8,8,8},{1,1,1,1},{9,9,9,9}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 3);
    dns_client_set_transport(mock_record_to);
    unsigned char ips[8][16]; int fam[8];
    dns_client_resolve("test.com", DNS_AF_INET, ips, fam, 8, 3000);
    // 3000ms / 3 nameservers = 1000ms per ns
    assert(g_last_timeout == 1000);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
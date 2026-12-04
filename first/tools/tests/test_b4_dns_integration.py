"""B4-T5: B4 批次集成测试 — DNS 解析端到端验收."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define FSOS_SERIAL_H
static void serial_debug_putc(char c){(void)c;}
int vfs_open(const char* cwd, const char* path, int flags, int mode){(void)cwd;(void)path;(void)flags;(void)mode;return -1;}
int64_t vfs_read(int ofd, void* buf, uint64_t len){(void)ofd;(void)buf;(void)len;return -1;}
int vfs_close(int ofd){(void)ofd;return 0;}
#include "dns_client.c"
#include "net.c"
static uint32_t ticks;
static int fail_send, tx_count, poll_count;
static unsigned char sent[1600]; static int sent_len;
static int (*on_poll)(void);
static unsigned char g_respond_only[4];  // 非 0 时仅响应该 nameserver IP
uint32_t get_ticks(void){return ticks;}
void sleep_ms(uint32_t n){ticks+=n;}
int sched_create_thread(void(*fn)(void),const char*name){(void)fn;(void)name;return 1;}
static int send_frame(const void*p,int n){if(fail_send)return -1;assert(n<=1600);memcpy(sent,p,n);sent_len=n;tx_count++;return 0;}
static int poll_frame(void){poll_count++;return on_poll ? on_poll() : 0;}
static netdev_t adapter={"fixture",{0x52,0x54,0,0x12,0x34,0x56},1,1,send_frame,poll_frame};
static void reset(void){ticks=0;fail_send=tx_count=poll_count=0;on_poll=0;adapter.link_up=1;g_poll_lock=0;memset(g_respond_only,0,4);netdev_register(&adapter);assert(net_init()==0);}
static const unsigned char server_ip[4]={10,0,2,2}, client_ip[4]={10,0,2,15}, mask_ip[4]={255,255,255,0};
static const unsigned char ns2_ip[4]={10,0,2,3};
static const unsigned char server_mac[6]={0x52,0x55,10,0,2,2};
static const unsigned char ns2_mac[6]={0x52,0x55,10,0,2,3};
static void configured(void){reset();net_set_ip(client_ip,mask_ip,server_ip);memcpy(g_st.dns,server_ip,4);arp_cache(server_ip,server_mac);arp_cache(ns2_ip,ns2_mac);}
static int ip_frame(unsigned char* f,int proto,int payload){
    memset(f,0,1600);memcpy(f,adapter.mac,6);memcpy(f+6,server_mac,6);wr16(f+12,0x800);
    unsigned char*ip=f+14;ip[0]=0x45;wr16(ip+2,20+payload);ip[8]=64;ip[9]=proto;
    memcpy(ip+12,server_ip,4);memcpy(ip+16,client_ip,4);return 34;
}
static void ip_finish(unsigned char*f){wr16(f+24,0);wr16(f+24,csum16(f+14,20));}
// 通用 DNS 应答: 检查 g_respond_only, 仅响应对应 nameserver
static int answer_dns(void){
    if (g_respond_only[0]|g_respond_only[1]|g_respond_only[2]|g_respond_only[3]) {
        if (memcmp(sent+30, g_respond_only, 4) != 0) return 0;
    }
    on_poll=0;
    unsigned char f[1600];int qlen=sent_len-42;int u=ip_frame(f,17,8+qlen+16);
    memcpy(f+26, sent+30, 4);
    wr16(f+u,53);wr16(f+u+2,g_dns_sport);wr16(f+u+4,8+qlen+16);
    unsigned char*p=f+u+8;memcpy(p,sent+42,qlen);wr16(p+2,0x8180);wr16(p+6,1);
    int o=qlen;p[o++]=0xc0;p[o++]=12;wr16(p+o,1);o+=2;wr16(p+o,1);o+=2;
    wr16(p+o,30);o+=2;wr16(p+o,0);o+=2;wr16(p+o,4);o+=2;
    memcpy(p+o,client_ip,4);o+=4;
    ip_finish(f);net_rx_frame(f,34+8+o);return 1;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestB4DnsIntegration(unittest.TestCase):
    def test_chrome_getaddrinfo_example_com(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();on_poll=answer_dns;
    unsigned char ip[4];
    assert(net_dns_resolve("example.com",ip,5000)==0);
    assert(!memcmp(ip,client_ip,4));
    return 0;
}
''', [], stub_gfx=False)

    def test_cache_hit_no_retransmit(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();on_poll=answer_dns;
    unsigned char ip[4];
    assert(net_dns_resolve("cached.example",ip,5000)==0);
    int before=tx_count;
    on_poll=0;
    assert(net_dns_resolve("cached.example",ip,5000)==0);
    assert(tx_count==before);
    assert(!memcmp(ip,client_ip,4));
    return 0;
}
''', [], stub_gfx=False)

    def test_multi_nameserver_failover(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();
    // 设置两个 nameserver: ns1=server_ip, ns2=ns2_ip
    g_st.dns_servers[0][0]=10;g_st.dns_servers[0][1]=0;g_st.dns_servers[0][2]=2;g_st.dns_servers[0][3]=2;
    g_st.dns_servers[1][0]=10;g_st.dns_servers[1][1]=0;g_st.dns_servers[1][2]=2;g_st.dns_servers[1][3]=3;
    g_st.dns_count=2;
    // 仅响应 ns2
    memcpy(g_respond_only, ns2_ip, 4);
    on_poll=answer_dns;
    unsigned char ip[4];
    assert(net_dns_resolve("failover.test",ip,5000)==0);
    assert(!memcmp(ip,client_ip,4));
    return 0;
}
''', [], stub_gfx=False)

    def test_resolution_latency_within_timeout(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();on_poll=answer_dns;
    unsigned char ip[4];
    uint32_t t0=ticks;
    assert(net_dns_resolve("latency.test",ip,5000)==0);
    uint32_t elapsed=ticks-t0;
    // 可达 nameserver 应在 5s 内返回
    assert(elapsed < 5000);
    return 0;
}
''', [], stub_gfx=False)

    def test_all_nameservers_unreachable(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();
    // 不设置 on_poll, 无人响应
    on_poll=0;
    unsigned char ip[4];
    int ret=net_dns_resolve("unreachable.test",ip,3000);
    assert(ret < 0);
    return 0;
}
''', [], stub_gfx=False)

    def test_cache_flush_forces_requery(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();on_poll=answer_dns;
    unsigned char ip[4];
    assert(net_dns_resolve("flush.test",ip,5000)==0);
    int before=tx_count;
    dns_client_cache_flush();
    on_poll=answer_dns;
    assert(net_dns_resolve("flush.test",ip,5000)==0);
    assert(tx_count > before);
    return 0;
}
''', [], stub_gfx=False)

    def test_transport_wired_through_net_init(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();on_poll=answer_dns;
    // net_init 已调用 dns_client_set_transport(net_dns_transport)
    // 通过实际解析成功来验证 transport 回调已正确接线
    unsigned char ip[4];
    assert(net_dns_resolve("wired.integration",ip,5000)==0);
    assert(!memcmp(ip,client_ip,4));
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()
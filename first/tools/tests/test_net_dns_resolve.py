"""B4-T4: net_dns_resolve 完整实现与 getaddrinfo 桥接单元测试."""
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
uint32_t get_ticks(void){return ticks;}
void sleep_ms(uint32_t n){ticks+=n;}
int sched_create_thread(void(*fn)(void),const char*name){(void)fn;(void)name;return 1;}
static int send_frame(const void*p,int n){if(fail_send)return -1;assert(n<=1600);memcpy(sent,p,n);sent_len=n;tx_count++;return 0;}
static int poll_frame(void){poll_count++;return on_poll ? on_poll() : 0;}
static netdev_t adapter={"fixture",{0x52,0x54,0,0x12,0x34,0x56},1,1,send_frame,poll_frame};
static void reset(void){ticks=0;fail_send=tx_count=poll_count=0;on_poll=0;adapter.link_up=1;g_poll_lock=0;netdev_register(&adapter);assert(net_init()==0);}
static const unsigned char server_ip[4]={10,0,2,2}, client_ip[4]={10,0,2,15}, mask_ip[4]={255,255,255,0};
static const unsigned char server_mac[6]={0x52,0x55,10,0,2,2};
static void configured(void){reset();net_set_ip(client_ip,mask_ip,server_ip);memcpy(g_st.dns,server_ip,4);arp_cache(server_ip,server_mac);}
static int ip_frame(unsigned char* f,int proto,int payload){
    memset(f,0,1600);memcpy(f,adapter.mac,6);memcpy(f+6,server_mac,6);wr16(f+12,0x800);
    unsigned char*ip=f+14;ip[0]=0x45;wr16(ip+2,20+payload);ip[8]=64;ip[9]=proto;
    memcpy(ip+12,server_ip,4);memcpy(ip+16,client_ip,4);return 34;
}
static void ip_finish(unsigned char*f){wr16(f+24,0);wr16(f+24,csum16(f+14,20));}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestNetDnsResolve(unittest.TestCase):
    def test_resolves_domain_via_dns_client(self):
        run_c(ADAPTER + r'''
static int answer_dns(void){
    on_poll=0;
    unsigned char f[1600];int qlen=sent_len-42;int u=ip_frame(f,17,8+qlen+16);
    wr16(f+u,53);wr16(f+u+2,g_dns_sport);wr16(f+u+4,8+qlen+16);
    unsigned char*p=f+u+8;memcpy(p,sent+42,qlen);wr16(p+2,0x8180);wr16(p+6,1);
    int o=qlen;p[o++]=0xc0;p[o++]=12;wr16(p+o,1);o+=2;wr16(p+o,1);o+=2;wr16(p+o,30);o+=2;wr16(p+o,0);o+=2;wr16(p+o,4);o+=2;
    memcpy(p+o,client_ip,4);o+=4;
    ip_finish(f);net_rx_frame(f,34+8+o);return 1;
}
int main(void){
    configured();on_poll=answer_dns;
    unsigned char ip[4];
    assert(net_dns_resolve("example.com",ip,100)==0);
    assert(!memcmp(ip,client_ip,4));
    return 0;
}
''', [], stub_gfx=False)

    def test_point_ip_returned_directly(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();
    unsigned char ip[4];
    assert(net_dns_resolve("192.168.1.1",ip,100)==0);
    assert(ip[0]==192 && ip[1]==168 && ip[2]==1 && ip[3]==1);
    return 0;
}
''', [], stub_gfx=False)

    def test_no_dns_server_returns_error(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();net_set_ip(client_ip,mask_ip,server_ip);
    // 不设置 g_st.dns
    unsigned char ip[4];
    assert(net_dns_resolve("example.com",ip,100)<0);
    return 0;
}
''', [], stub_gfx=False)

    def test_null_host_returns_error(self):
        run_c(ADAPTER + r'''
int main(void){
    configured();
    unsigned char ip[4];
    assert(net_dns_resolve(0,ip,100)<0);
    assert(net_dns_resolve("",ip,100)<0);
    return 0;
}
''', [], stub_gfx=False)

    def test_cache_hit_on_second_resolve(self):
        run_c(ADAPTER + r'''
static int answer_dns(void){
    on_poll=0;
    unsigned char f[1600];int qlen=sent_len-42;int u=ip_frame(f,17,8+qlen+16);
    wr16(f+u,53);wr16(f+u+2,g_dns_sport);wr16(f+u+4,8+qlen+16);
    unsigned char*p=f+u+8;memcpy(p,sent+42,qlen);wr16(p+2,0x8180);wr16(p+6,1);
    int o=qlen;p[o++]=0xc0;p[o++]=12;wr16(p+o,1);o+=2;wr16(p+o,1);o+=2;wr16(p+o,30);o+=2;wr16(p+o,0);o+=2;wr16(p+o,4);o+=2;
    memcpy(p+o,client_ip,4);o+=4;
    ip_finish(f);net_rx_frame(f,34+8+o);return 1;
}
int main(void){
    configured();on_poll=answer_dns;
    unsigned char ip[4];
    assert(net_dns_resolve("cached.example",ip,100)==0);
    int before=tx_count;
    // 第二次应命中缓存, 不发送新查询
    on_poll=0;
    assert(net_dns_resolve("cached.example",ip,100)==0);
    assert(tx_count==before);
    assert(!memcmp(ip,client_ip,4));
    return 0;
}
''', [], stub_gfx=False)

    def test_net_h_interface_unchanged(self):
        run_c(ADAPTER + r'''
int main(void){
    // net.h 声明: int net_dns_resolve(const char* host, uint8_t ip_out[4], int timeout_ms);
    // 验证签名兼容: 接受 const char*, uint8_t[], int, 返回 int
    configured();
    unsigned char ip[4];
    int ret = net_dns_resolve("test.com", ip, 50);
    (void)ret;  // 不关心结果, 只验证编译通过
    return 0;
}
''', [], stub_gfx=False)

    def test_transport_callback_wired(self):
        run_c(ADAPTER + r'''
static int answer_dns(void){
    on_poll=0;
    unsigned char f[1600];int qlen=sent_len-42;int u=ip_frame(f,17,8+qlen+16);
    wr16(f+u,53);wr16(f+u+2,g_dns_sport);wr16(f+u+4,8+qlen+16);
    unsigned char*p=f+u+8;memcpy(p,sent+42,qlen);wr16(p+2,0x8180);wr16(p+6,1);
    int o=qlen;p[o++]=0xc0;p[o++]=12;wr16(p+o,1);o+=2;wr16(p+o,1);o+=2;wr16(p+o,30);o+=2;wr16(p+o,0);o+=2;wr16(p+o,4);o+=2;
    memcpy(p+o,client_ip,4);o+=4;
    ip_finish(f);net_rx_frame(f,34+8+o);return 1;
}
int main(void){
    configured();on_poll=answer_dns;
    // 验证 net_init 已接线 transport (net_dns_transport)
    // 通过实际解析成功来间接验证
    unsigned char ip[4];
    assert(net_dns_resolve("wired.test",ip,100)==0);
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()
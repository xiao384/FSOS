"""B4-T1: DNS 报文构造与解析模块单元测试."""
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
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestDnsPacket(unittest.TestCase):
    def test_build_query_type_a(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    unsigned char buf[DNS_PACKET_MAX];
    int n = dns_build_query(buf, sizeof(buf), 0xABCD, "example.com", DNS_TYPE_A);
    assert(n > 0);
    // Header
    assert(buf[0]==0xAB && buf[1]==0xCD);       // ID
    assert(buf[2]==0x01 && buf[3]==0x00);       // flags RD=1
    assert(buf[4]==0 && buf[5]==1);             // QDCOUNT=1
    assert(buf[6]==0 && buf[7]==0);             // ANCOUNT=0
    // Question: [7]example[3]com[0]
    int o = 12;
    assert(buf[o]==7); o++; assert(memcmp(buf+o,"example",7)==0); o+=7;
    assert(buf[o]==3); o++; assert(memcmp(buf+o,"com",3)==0); o+=3;
    assert(buf[o]==0); o++;                       // 根标签
    assert(buf[o]==0 && buf[o+1]==DNS_TYPE_A); o+=2;
    assert(buf[o]==0 && buf[o+1]==DNS_CLASS_IN); o+=2;
    assert(o == n);
    return 0;
}
''', [], stub_gfx=True)

    def test_build_query_type_aaaa_multi_label(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    unsigned char buf[DNS_PACKET_MAX];
    int n = dns_build_query(buf, sizeof(buf), 0x1234, "a.b.c.example.com", DNS_TYPE_AAAA);
    assert(n > 0);
    assert(buf[0]==0x12 && buf[1]==0x34);
    int o = 12;
    assert(buf[o]==1); assert(buf[o+1]=='a'); o+=2;
    assert(buf[o]==1); assert(buf[o+1]=='b'); o+=2;
    assert(buf[o]==1); assert(buf[o+1]=='c'); o+=2;
    assert(buf[o]==7); assert(memcmp(buf+o+1,"example",7)==0); o+=8;
    assert(buf[o]==3); assert(memcmp(buf+o+1,"com",3)==0); o+=4;
    assert(buf[o]==0); o++;
    assert(buf[o]==0 && buf[o+1]==DNS_TYPE_AAAA);
    return 0;
}
''', [], stub_gfx=True)

    def test_build_query_rejects_invalid(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    unsigned char buf[DNS_PACKET_MAX];
    assert(dns_build_query(0, sizeof(buf), 1, "x", DNS_TYPE_A) == -1);
    assert(dns_build_query(buf, 10, 1, "x", DNS_TYPE_A) == -1);
    assert(dns_build_query(buf, sizeof(buf), 1, "", DNS_TYPE_A) == -1);
    // 标签过长 (>63) 应失败
    char longlab[70]; memset(longlab,'a',69); longlab[69]=0;
    assert(dns_build_query(buf, sizeof(buf), 1, longlab, DNS_TYPE_A) == -1);
    return 0;
}
''', [], stub_gfx=True)

    def test_parse_response_a_record(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
static int build_response_a(unsigned char* buf, uint16_t id, const char* host,
                            const unsigned char* ip, uint32_t ttl){
    int n = dns_build_query(buf, 512, id, host, DNS_TYPE_A);
    assert(n > 0);
    // 改为响应
    buf[2] = 0x81; buf[3] = 0x80;  // QR=1 RD=1
    // ANCOUNT=1
    buf[6]=0; buf[7]=1;
    // Answer: 压缩指针指向 question (offset 12)
    int o = n;
    buf[o++]=0xC0; buf[o++]=12;
    buf[o++]=0; buf[o++]=DNS_TYPE_A;     // TYPE
    buf[o++]=0; buf[o++]=DNS_CLASS_IN;   // CLASS
    buf[o++]=(ttl>>24)&0xFF; buf[o++]=(ttl>>16)&0xFF; buf[o++]=(ttl>>8)&0xFF; buf[o++]=ttl&0xFF;
    buf[o++]=0; buf[o++]=4;              // RDLENGTH=4
    buf[o++]=ip[0]; buf[o++]=ip[1]; buf[o++]=ip[2]; buf[o++]=ip[3];
    return o;
}
int main(void){
    unsigned char buf[512];
    const unsigned char ip[4]={93,184,216,34};
    int n = build_response_a(buf, 0xABCD, "example.com", ip, 300);
    unsigned char ips[8][16]; int fam[8]; uint32_t ttl;
    int cnt = dns_parse_response(buf, n, 0xABCD, DNS_TYPE_A, ips, fam, 8, &ttl);
    assert(cnt == 1);
    assert(fam[0] == DNS_AF_INET);
    assert(ips[0][0]==93 && ips[0][1]==184 && ips[0][2]==216 && ips[0][3]==34);
    assert(ttl == 300);
    return 0;
}
''', [], stub_gfx=True)

    def test_parse_response_aaaa_record(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    unsigned char buf[512];
    int n = dns_build_query(buf, 512, 0x4242, "ipv6.example.com", DNS_TYPE_AAAA);
    assert(n > 0);
    buf[2]=0x81; buf[3]=0x80; buf[6]=0; buf[7]=1;
    int o = n;
    buf[o++]=0xC0; buf[o++]=12;
    buf[o++]=0; buf[o++]=DNS_TYPE_AAAA;
    buf[o++]=0; buf[o++]=DNS_CLASS_IN;
    uint32_t ttl=600; buf[o++]=(ttl>>24)&0xFF; buf[o++]=(ttl>>16)&0xFF; buf[o++]=(ttl>>8)&0xFF; buf[o++]=ttl&0xFF;
    buf[o++]=0; buf[o++]=16;
    unsigned char ipv6[16]={0x20,0x01,0x0d,0xb8,0,0,0,0,0,0,0,0,0,0,0,1};
    memcpy(buf+o, ipv6, 16); o+=16;
    unsigned char ips[8][16]; int fam[8]; uint32_t t;
    int cnt = dns_parse_response(buf, o, 0x4242, DNS_TYPE_AAAA, ips, fam, 8, &t);
    assert(cnt==1 && fam[0]==DNS_AF_INET6 && t==600);
    assert(memcmp(ips[0], ipv6, 16)==0);
    return 0;
}
''', [], stub_gfx=True)

    def test_parse_response_multiple_a_records(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    unsigned char buf[512];
    int n = dns_build_query(buf, 512, 0x01, "multi.example.com", DNS_TYPE_A);
    assert(n > 0);
    buf[2]=0x81; buf[3]=0x80; buf[6]=0; buf[7]=3;  // 3 answers
    int o = n;
    for(int r=0;r<3;r++){
        buf[o++]=0xC0; buf[o++]=12;
        buf[o++]=0; buf[o++]=DNS_TYPE_A;
        buf[o++]=0; buf[o++]=DNS_CLASS_IN;
        buf[o++]=0; buf[o++]=0; buf[o++]=0; buf[o++]=60;
        buf[o++]=0; buf[o++]=4;
        buf[o++]=10; buf[o++]=0; buf[o++]=0; buf[o++]=(unsigned char)(r+1);
    }
    unsigned char ips[8][16]; int fam[8]; uint32_t ttl;
    int cnt = dns_parse_response(buf, o, 0x01, DNS_TYPE_A, ips, fam, 8, &ttl);
    assert(cnt==3 && ttl==60);
    for(int r=0;r<3;r++) assert(ips[r][3]==r+1 && fam[r]==DNS_AF_INET);
    return 0;
}
''', [], stub_gfx=True)

    def test_parse_response_rejects_malformed(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
static int make_good(unsigned char* buf){
    int n = dns_build_query(buf, 512, 0x99, "test.com", DNS_TYPE_A);
    buf[2]=0x81; buf[3]=0x80; buf[6]=0; buf[7]=1;
    int o=n; buf[o++]=0xC0; buf[o++]=12;
    buf[o++]=0; buf[o++]=DNS_TYPE_A; buf[o++]=0; buf[o++]=DNS_CLASS_IN;
    buf[o++]=0; buf[o++]=0; buf[o++]=0; buf[o++]=30;
    buf[o++]=0; buf[o++]=4; buf[o++]=1; buf[o++]=2; buf[o++]=3; buf[o++]=4;
    return o;
}
int main(void){
    unsigned char buf[512], copy[512];
    int n = make_good(buf);
    unsigned char ips[8][16]; int fam[8]; uint32_t ttl;
    // 正常应成功
    assert(dns_parse_response(buf, n, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==1);
    // 错误 ID
    memcpy(copy,buf,n); copy[1]^=0xFF;
    assert(dns_parse_response(copy, n, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==-1);
    // QR=0 (不是响应)
    memcpy(copy,buf,n); copy[2]&=0x7F;
    assert(dns_parse_response(copy, n, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==-1);
    // rcode != 0
    memcpy(copy,buf,n); copy[3]|=0x03;
    assert(dns_parse_response(copy, n, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==-1);
    // TC=1 (截断)
    memcpy(copy,buf,n); copy[2]|=0x02;
    assert(dns_parse_response(copy, n, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==-1);
    // 太短
    assert(dns_parse_response(buf, 11, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==-1);
    // 无答案 (ANCOUNT=0)
    memcpy(copy,buf,n); copy[6]=0; copy[7]=0;
    assert(dns_parse_response(copy, n, 0x99, DNS_TYPE_A, ips, fam, 8, &ttl)==-1);
    // 类型不匹配 (查 AAAA 但响应是 A)
    assert(dns_parse_response(buf, n, 0x99, DNS_TYPE_AAAA, ips, fam, 8, &ttl)==-1);
    return 0;
}
''', [], stub_gfx=True)

    def test_cache_insert_and_lookup(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ips[2][16]={{93,184,216,34},{93,184,216,35}};
    int fam[2]={DNS_AF_INET,DNS_AF_INET};
    dns_cache_insert("example.com", (const unsigned char(*)[16])ips, fam, 2, 300);
    unsigned char out[8][16]; int ofam[8];
    int n = dns_cache_lookup("example.com", DNS_AF_UNSPEC, out, ofam, 8);
    assert(n==2);
    assert(out[0][0]==93 && out[1][1]==184);
    // 过滤 AF_INET
    n = dns_cache_lookup("example.com", DNS_AF_INET, out, ofam, 8);
    assert(n==2);
    // 未命中
    assert(dns_cache_lookup("noexist.com", DNS_AF_UNSPEC, out, ofam, 8)==-1);
    return 0;
}
''', [], stub_gfx=True)

    def test_cache_ttl_expiry(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ips[1][16]={{8,8,8,8}};
    int fam[1]={DNS_AF_INET};
    g_dc_ticks = 1000;
    dns_cache_insert("test.com", (const unsigned char(*)[16])ips, fam, 1, 5); // TTL=5s
    unsigned char out[8][16]; int ofam[8];
    g_dc_ticks = 1500;  // 0.5s 后
    assert(dns_cache_lookup("test.com", DNS_AF_UNSPEC, out, ofam, 8)==1);
    g_dc_ticks = 7000;  // 6s 后, 过期
    assert(dns_cache_lookup("test.com", DNS_AF_UNSPEC, out, ofam, 8)==-1);
    return 0;
}
''', [], stub_gfx=True)

    def test_cache_lru_replacement(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    dns_cache_reset();
    unsigned char ips[1][16]={{1,2,3,4}};
    int fam[1]={DNS_AF_INET};
    // 填满缓存
    char host[32];
    for(int i=0;i<DNS_CACHE_SIZE;i++){
        g_dc_ticks = (uint32_t)i;
        sprintf(host,"h%d.com",i);
        dns_cache_insert(host, (const unsigned char(*)[16])ips, fam, 1, 9999);
    }
    // 全部应命中
    unsigned char out[8][16]; int ofam[8];
    for(int i=0;i<DNS_CACHE_SIZE;i++){
        sprintf(host,"h%d.com",i);
        g_dc_ticks = 100;
        assert(dns_cache_lookup(host, DNS_AF_UNSPEC, out, ofam, 8)==1);
    }
    // 插入新条目, 应替换 LRU (h0.com, last_used=0)
    g_dc_ticks = 200;
    dns_cache_insert("new.com", (const unsigned char(*)[16])ips, fam, 1, 9999);
    g_dc_ticks = 200;
    assert(dns_cache_lookup("h0.com", DNS_AF_UNSPEC, out, ofam, 8)==-1);
    assert(dns_cache_lookup("new.com", DNS_AF_UNSPEC, out, ofam, 8)==1);
    return 0;
}
''', [], stub_gfx=True)

    def test_resolv_conf_parse(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    const char* conf =
        "# resolv.conf\n"
        "nameserver 8.8.8.8\n"
        "nameserver 1.1.1.1\n"
        "search example.com\n"
        "nameserver 9.9.9.9\n";
    int n = dns_parse_resolv_conf(conf);
    assert(n==3);
    unsigned char ns[3][4];
    int cnt = dns_get_nameservers(ns, 3);
    assert(cnt==3);
    assert(ns[0][0]==8 && ns[0][1]==8 && ns[0][2]==8 && ns[0][3]==8);
    assert(ns[1][0]==1 && ns[1][1]==1 && ns[1][2]==1 && ns[1][3]==1);
    assert(ns[2][0]==9 && ns[2][1]==9 && ns[2][2]==9 && ns[2][3]==9);
    // 空配置
    assert(dns_parse_resolv_conf("")==0);
    // 只有注释
    assert(dns_parse_resolv_conf("# comment\n")==0);
    // 格式错误
    assert(dns_parse_resolv_conf("nameserver not.an.ip\n")==0);
    return 0;
}
''', [], stub_gfx=True)

    def test_nameserver_set_get(self):
        run_c(r'''
#include <assert.h>
#include "dns_client.h"
''' + STUBS + r'''
#include "dns_client.c"
int main(void){
    unsigned char ns[3][4]={{8,8,8,8},{1,1,1,1},{9,9,9,9}};
    dns_set_nameservers((const unsigned char(*)[4])ns, 3);
    unsigned char out[3][4];
    int n = dns_get_nameservers(out, 3);
    assert(n==3);
    assert(out[0][3]==8 && out[1][3]==1 && out[2][3]==9);
    // 超过最大值截断
    dns_set_nameservers((const unsigned char(*)[4])ns, 5);
    assert(dns_get_nameservers(out, 3)==DNS_MAX_NAMESERVERS);
    return 0;
}
''', [], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()
"""Run the actual network stack against bounded local Ethernet fixtures."""
import shutil
import unittest

from test_gui_framework import run_c


ADAPTER = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define FSOS_SERIAL_H
static void serial_debug_putc(char c){(void)c;}
/* resolv.conf 读取依赖的 vfs 接口桩: 测试中无文件系统, 一律返回失败,
   使 dns_client_init 优雅回退到默认 nameserver (8.8.8.8), 不影响协议逻辑测试。 */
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
static int dhcp_packet(unsigned char*f,int type){
    int u=ip_frame(f,17,8+274);memcpy(f+30,IP_BCAST,4);
    wr16(f+u,67);wr16(f+u+2,68);wr16(f+u+4,8+274);
    unsigned char*p=f+u+8;p[0]=2;p[1]=1;p[2]=6;
    p[4]=g_dhcp_xid>>24;p[5]=g_dhcp_xid>>16;p[6]=g_dhcp_xid>>8;p[7]=g_dhcp_xid;
    memcpy(p+16,client_ip,4);memcpy(p+28,adapter.mac,6);
    p[236]=0x63;p[237]=0x82;p[238]=0x53;p[239]=0x63;
    int o=240;p[o++]=53;p[o++]=1;p[o++]=type;
    p[o++]=54;p[o++]=4;memcpy(p+o,server_ip,4);o+=4;
    p[o++]=1;p[o++]=4;memcpy(p+o,mask_ip,4);o+=4;
    p[o++]=3;p[o++]=4;memcpy(p+o,server_ip,4);o+=4;
    p[o++]=6;p[o++]=4;memcpy(p+o,server_ip,4);o+=4;p[o++]=255;
    ip_finish(f);return 34+8+274;
}
static int dhcp_lease_packet(unsigned char*f,int type,uint32_t lease,uint32_t t1,uint32_t t2){
    dhcp_packet(f,type);unsigned char*p=f+42;int o=240;
    while(p[o]!=255){int len=p[o+1];o+=2+len;}
    const int codes[3]={51,58,59};uint32_t values[3]={lease,t1,t2};
    for(int i=0;i<3;i++){p[o++]=codes[i];p[o++]=4;p[o++]=values[i]>>24;p[o++]=values[i]>>16;p[o++]=values[i]>>8;p[o++]=values[i];}
    p[o++]=255;wr16(f+16,20+8+o);wr16(f+38,8+o);ip_finish(f);return 42+o;
}
static void bind_lease(uint32_t lease,uint32_t t1,uint32_t t2){
    unsigned char f[1600];int n=dhcp_lease_packet(f,2,lease,t1,t2);net_rx_frame(f,n);
    assert(g_dhcp_state==2);n=dhcp_lease_packet(f,5,lease,t1,t2);net_rx_frame(f,n);assert(g_dhcp_state==3);
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestNetworkStack(unittest.TestCase):
    def test_dhcp_lease_renew_rebind_expire_and_clock_wrap(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();bind_lease(16,4,12);assert(g_dhcp_lease_ms==16000 && g_st.dhcp_bound);
    arp_cache(server_ip,server_mac);uint32_t xid=g_dhcp_xid;ticks=4000;net_poll();
    assert(g_dhcp_state==4 && g_st.dhcp_bound && net_dhcp_progress()==1 && g_dhcp_xid!=xid);
    assert(!memcmp(sent+30,server_ip,4) && !memcmp(sent+26,client_ip,4));
    assert(!memcmp(sent+42+12,client_ip,4));
    for(int o=42+240;sent[o]!=255;){int code=sent[o++],len=sent[o++];assert(code!=50 && code!=54);o+=len;}
    unsigned char f[1600];int n=dhcp_lease_packet(f,5,40,20,35);net_rx_frame(f,n);
    assert(g_dhcp_state==3 && g_dhcp_elapsed==0 && g_dhcp_lease_ms==40000);
    ticks=24000;net_poll();assert(g_dhcp_state==4);ticks=39000;net_poll();
    assert(g_dhcp_state==5 && !memcmp(sent+30,IP_BCAST,4) && !memcmp(sent+42+12,client_ip,4));
    ticks=44000;net_poll();assert(g_dhcp_state==1 && !g_st.dhcp_bound && ip_eq(g_st.ip,IP_ZERO));
    // A finite lease survives the 32-bit millisecond clock wrapping.
    ticks=0xfffff000u;net_dhcp_start();bind_lease(16,4,12);arp_cache(server_ip,server_mac);
    ticks+=5000;net_poll();assert(g_dhcp_state==4 && g_dhcp_elapsed==5000);
    n=dhcp_lease_packet(f,6,16,4,12);net_rx_frame(f,n);assert(!g_st.dhcp_bound && g_dhcp_state==-1);
    ticks+=10000;net_poll();assert(g_dhcp_state==1);
    bind_lease(0xffffffffu,0,0);ticks+=1000000;net_poll();assert(g_dhcp_state==3 && g_st.dhcp_bound);
    return 0;
}
''', [], stub_gfx=False)

    def test_dhcp_retries_arp_without_blocking_and_rejects_configuration_poisoning(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();unsigned char f[1600];int n=dhcp_packet(f,2);net_rx_frame(f,n);
    assert(g_st.dns_count==0 && ip_eq(g_st.dns,IP_ZERO)); // OFFER is not a lease
    n=dhcp_packet(f,5);f[42+16]++;net_rx_frame(f,n);assert(g_st.dns_count==0);
    n=dhcp_lease_packet(f,5,16,4,12);net_rx_frame(f,n);assert(g_st.dns_count==1);
    ticks=4000;net_poll();assert(g_dhcp_state==4 && g_dhcp_pending_arp && rd16(sent+12)==0x806);
    arp_cache(server_ip,server_mac);ticks+=1000;net_poll();
    assert(g_dhcp_state==4 && !g_dhcp_pending_arp && rd16(sent+12)==0x800);
    n=dhcp_lease_packet(f,5,16,4,12);f[42+248]++;net_rx_frame(f,n); // wrong DHCP server
    assert(g_dhcp_state==4 && !memcmp(g_st.dns,server_ip,4));
    ticks=12000;net_poll();assert(g_dhcp_state==5);
    n=dhcp_lease_packet(f,5,16,4,12);f[42+248]++;net_rx_frame(f,n); // another server may rebind
    assert(g_dhcp_state==3 && g_st.dhcp_bound);
    adapter.link_up=0;net_poll();assert(!g_st.dhcp_bound && g_st.dns_count==0);
    adapter.link_up=1;net_poll();assert(g_dhcp_state==1);
    for(int i=0;i<5;i++){ticks+=1001;net_poll();}assert(g_dhcp_state==-1);
    ticks+=10000;net_poll();assert(g_dhcp_state==1);return 0;
}
''', [], stub_gfx=False)

    def test_link_changes_clear_addresses_and_static_configuration_survives_reconnect(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();bind_lease(60,30,50);netdev_t wifi={"fixture-wifi",{2,1,2,3,4,5},1,1,send_frame,0,1};
    netdev_register(&wifi);net_poll();assert(g_st.link_type==LINK_WIRED);
    adapter.link_up=0;net_poll();assert(g_st.link_type==LINK_WIRELESS && !g_st.dhcp_bound && g_dhcp_state==1);
    assert(!memcmp(g_st.mac,wifi.mac,6) && !strcmp(g_st.nic_name,"fixture-wifi"));
    adapter.link_up=1;net_poll();assert(g_st.link_type==LINK_WIRED && !memcmp(g_st.mac,adapter.mac,6));
    g_wifi_nd=0;net_set_ip(client_ip,mask_ip,server_ip);int before=tx_count;
    adapter.link_up=0;net_poll();assert(ip_eq(g_st.ip,IP_ZERO));adapter.link_up=1;net_poll();
    assert(!memcmp(g_st.ip,client_ip,4) && g_dhcp_state==0 && tx_count==before);
    net_set_enabled(0);net_set_enabled(1);assert(!memcmp(g_st.ip,client_ip,4) && tx_count==before);
    ticks+=20000;net_poll();assert(g_dhcp_state==0);return 0;
}
''', [], stub_gfx=False)

    def test_enable_disable_dhcp_and_bounded_text(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();assert(g_st.enabled && net_dhcp_progress()==0 && tx_count==1);
    unsigned char f[1600];int n=dhcp_packet(f,2);net_rx_frame(f,n);assert(g_dhcp_state==2);
    int requested=0;for(int o=42+240;o<sent_len && sent[o]!=255;){int code=sent[o++];if(!code)continue;int len=sent[o++];if(code==50){assert(len==4 && !memcmp(sent+o,client_ip,4));requested=1;}o+=len;}assert(requested);
    n=dhcp_packet(f,5);net_rx_frame(f,n);assert(net_dhcp_progress()==1 && !memcmp(g_st.ip,client_ip,4));
    tcp_conn_t*c=tcp_alloc();c->state=2;arp_cache(server_ip,server_mac);int before=tx_count;
    assert(net_set_enabled(0)==0);assert(!g_st.enabled&&!g_st.dhcp_bound&&!g_st.arp_entries&&ip_eq(g_st.ip,IP_ZERO)&&c->state==-1);
    net_rx_frame(f,n);assert(!g_st.dhcp_bound);assert(net_ping(server_ip,10)<0);assert(net_dhcp_start()<0);assert(tx_count==before);
    assert(net_set_enabled(1)==0);assert(g_st.enabled && tx_count==before+1);
    fail_send=1;assert(net_dhcp_start()<0 && net_dhcp_progress()==-1);
    fail_send=0;assert(net_dhcp_start()==0);for(int i=0;i<6;i++){ticks+=1001;net_poll();}assert(net_dhcp_progress()==-1);
    adapter.link_up=0;net_poll();assert(!g_st.link_up&&!g_st.dhcp_bound);adapter.link_up=1;net_poll();assert(g_st.link_up&&net_dhcp_progress()==0);
    char text[400];for(int cap=0;cap<350;cap++){memset(text,0x5a,sizeof(text));int len=net_ifconfig(text,cap);assert(len>=0&&len<(cap?cap:1));assert(text[cap]==0x5a);if(cap)assert(text[len]==0);memset(text,0x5a,sizeof(text));len=net_arp_dump(text,cap);assert(text[cap]==0x5a);if(cap)assert(text[len]==0);}
    return 0;
}
''', [], stub_gfx=False)

    def test_rejects_malformed_or_unrelated_packets(self):
        run_c(ADAPTER + r'''
int main(void){
    reset();unsigned char f[1600],copy[1600];int n=dhcp_packet(f,2);memcpy(copy,f,sizeof(f));
    for(int len=0;len<n;len++){net_rx_frame(f,len);assert(g_dhcp_state==1);}
    int offsets[]={42,43,44,46,70,278};
    for(unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++){memcpy(f,copy,sizeof(f));f[offsets[i]]^=0x7f;net_rx_frame(f,n);assert(g_dhcp_state==1);}
    memcpy(f,copy,sizeof(f));wr16(f+38,7);net_rx_frame(f,n);assert(g_dhcp_state==1);
    memcpy(f,copy,sizeof(f));wr16(f+20,0x2000);ip_finish(f);net_rx_frame(f,n);assert(g_dhcp_state==1);
    memcpy(f,copy,sizeof(f));f[42+241]=255;net_rx_frame(f,n);assert(g_dhcp_state==1);
    n=dhcp_packet(f,5);net_rx_frame(f,n);assert(g_dhcp_state==1); // unsolicited ACK
    n=dhcp_packet(f,2);net_rx_frame(f,n);assert(g_dhcp_state==2);
    n=dhcp_packet(f,5);f[42+16]++;net_rx_frame(f,n);assert(g_dhcp_state==2);
    n=dhcp_packet(f,6);net_rx_frame(f,n);assert(g_dhcp_state==-1&&!g_st.dhcp_bound);
    configured();memset(f,0,sizeof(f));wr16(f+12,0x806);wr16(f+14,99);wr16(f+16,0x800);f[18]=6;f[19]=4;wr16(f+20,2);memcpy(f+28,server_ip,4);memcpy(f+38,client_ip,4);net_rx_frame(f,42);assert(g_st.arp_entries==1);
    return 0;
}
''', [], stub_gfx=False)

    def test_dns_wire_query_and_truncated_replies(self):
        run_c(ADAPTER + r'''
static int answer_dns(void){
    on_poll=0;uint8_t other[4];int old_id=g_dns_wait_id,before=tx_count;
    assert(net_dns_resolve("concurrent.local",other,100)<0 && g_dns_wait_id==old_id && tx_count==before);
    assert(sent_len>54 && rd16(sent+36)==53 && rd16(sent+46)==1 && rd16(sent+48)==0);
    unsigned char f[1600];int qlen=sent_len-42;int u=ip_frame(f,17,8+qlen+16);wr16(f+u,53);wr16(f+u+2,g_dns_sport);wr16(f+u+4,8+qlen+16);
    unsigned char*p=f+u+8;memcpy(p,sent+42,qlen);wr16(p+2,0x8180);wr16(p+6,1);int o=qlen;
    p[o++]=0xc0;p[o++]=12;wr16(p+o,1);o+=2;wr16(p+o,1);o+=2;o+=4;wr16(p+o,4);o+=2;memcpy(p+o,client_ip,4);o+=4;
    for(int n=0;n<o;n++){g_dns_got=0;dns_handle(p,n);assert(!g_dns_got);}
    ip_finish(f);net_rx_frame(f,34+8+o);return 1;
}
int main(void){configured();unsigned char ip[4];on_poll=answer_dns;assert(net_dns_resolve("fixture.local",ip,100)==0);assert(!memcmp(ip,client_ip,4));
char huge[400];memset(huge,'a',sizeof(huge));for(int i=30;i<399;i+=31)huge[i]='.';huge[399]=0;assert(net_dns_resolve(huge,ip,10)<0);assert(net_dns_resolve("bad..name",ip,10)<0);return 0;}
''', [], stub_gfx=False)

    def test_http_real_segmented_responses_and_failure(self):
        run_c(ADAPTER + r'''
static const char* response;static int response_pos,peer_phase,peer_delay;static uint32_t peer_seq;static char request[600];
static void peer_packet(int flags,const char*data,int len){
    tcp_conn_t*c=&g_conn[0];unsigned char f[1600];int o=ip_frame(f,6,20+len);unsigned char*t=f+o;
    wr16(t,c->dport);wr16(t+2,c->sport);uint32_t seq=peer_seq,ack=c->local_seq;
    t[4]=seq>>24;t[5]=seq>>16;t[6]=seq>>8;t[7]=seq;t[8]=ack>>24;t[9]=ack>>16;t[10]=ack>>8;t[11]=ack;
    wr16(t+12,0x5000|flags);wr16(t+14,4096);if(len)memcpy(t+20,data,len);
    wr16(t+16,transport_csum(f+14,6,t,20+len));ip_finish(f);net_rx_frame(f,54+len);
    peer_seq+=len+((flags&(TCP_SYN|TCP_FIN))?1:0);
}
static int peer_poll(void){
    if(peer_phase==0){peer_seq=5000;peer_packet(TCP_SYN|TCP_ACK,0,0);peer_phase=1;return 1;}
    if(peer_phase==1 && sent_len>54 && sent[23]==6 && (sent[47]&TCP_PSH)){
        int n=sent_len-54;memcpy(request,sent+54,n);request[n]=0;peer_phase=2;
    }
    if(peer_phase==2){ticks+=peer_delay;int left=(int)strlen(response)-response_pos;int n=left<23?left:23;peer_packet(TCP_ACK|(n==left?TCP_FIN:0),response+response_pos,n);response_pos+=n;if(n==left)peer_phase=3;return 1;}
    return 0;
}
static void begin(const char*s){configured();response=s;response_pos=peer_phase=peer_delay=0;on_poll=peer_poll;}
int main(void){
    char out[32];int off=-1;
    begin("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello net!");memset(out,0x5a,sizeof(out));assert(net_wget("http://10.0.2.2:8080/test",out,10,&off,0)==10);assert(!memcmp(out,"hello net!",10)&&out[10]==0x5a&&off==0);assert(strstr(request,"GET /test HTTP/1.1\r\n")&&strstr(request,"Host: 10.0.2.2:8080\r\n"));
    begin("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n5\r\n net!\r\n0\r\n\r\n");assert(net_wget("10.0.2.2/",out,10,&off,0)==10);assert(!memcmp(out,"hello net!",10));
    begin("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nshort");assert(net_wget("10.0.2.2/",out,20,0,0)<0);
    begin("HTTP/1.1 404 Missing\r\nContent-Length: 0\r\n\r\n");assert(net_wget("10.0.2.2/",out,20,0,0)<0);
    begin("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello net!");memset(out,0x5a,sizeof(out));assert(net_wget("10.0.2.2/",out,5,0,0)<0);assert(out[5]==0x5a);
    assert(net_wget("https://10.0.2.2/",out,10,0,0)<0);assert(net_set_enabled(0)==0);memset(out,0x5a,sizeof(out));assert(net_wget("http://10.0.2.2/",out,10,0,0)<0&&out[0]==0x5a);
    configured();fail_send=1;void*c=(void*)1;assert(net_tcp_connect(server_ip,80,&c,20)<0&&c==0);assert(!g_conn[0].in_use);
    // Each chunk arrives within its local timeout, but the whole download must expire.
    char slow[1024]="HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    for(int i=0;i<128;i++)strcat(slow,"1\r\na\r\n");strcat(slow,"0\r\n\r\n");char big[256];
    begin(slow);peer_delay=1100;assert(net_wget("10.0.2.2/slow",big,sizeof(big),0,0)<0);
    assert(ticks>=20000 && ticks<22000 && !g_wget_busy && !g_conn[0].in_use);
    return 0;
}
''', [], stub_gfx=False)

    def test_concurrent_ping_does_not_replace_active_request(self):
        run_c(ADAPTER + r'''
static int ping_reply(void){
    on_poll=0;uint8_t other[4]={1,1,1,1};int seq=g_icmp_wait_seq,before=tx_count;
    assert(net_ping(other,20)<0 && seq==g_icmp_wait_seq && tx_count==before);
    unsigned char f[1600];int o=ip_frame(f,1,8);f[o]=0;wr16(f+o+4,0x1234);wr16(f+o+6,seq);
    wr16(f+o+2,csum16(f+o,8));ip_finish(f);net_rx_frame(f,42);return 1;
}
int main(void){configured();on_poll=ping_reply;assert(net_ping(server_ip,100)>=0 && !g_ping_busy);return 0;}
''', [], stub_gfx=False)

    def test_tcp_reopens_window_and_accepts_overlapping_retransmission(self):
        run_c(ADAPTER + r'''
static void segment(tcp_conn_t*c,uint32_t seq,int count,int start){
    uint8_t t[1420]={0};wr16(t,80);wr16(t+2,c->sport);t[4]=seq>>24;t[5]=seq>>16;t[6]=seq>>8;t[7]=seq;
    wr16(t+12,0x5000|TCP_ACK);for(int i=0;i<count;i++)t[20+i]=(uint8_t)(start+i);
    tcp_input(server_ip,t,20+count);
}
int main(void){
    configured();tcp_conn_t*c=tcp_alloc();c->state=2;c->sport=32000;c->dport=80;c->remote_seq=100;
    memcpy(c->dst,server_ip,4);segment(c,100,1400,0);segment(c,1500,1400,1400);segment(c,2900,1400,2800);
    assert(c->remote_seq==4195 && c->advertised_window==0);int before=tx_count;
    uint8_t out[4096];assert(net_tcp_recv(c,out,sizeof(out),10)==4095);
    for(int i=0;i<4095;i++)assert(out[i]==(uint8_t)i);
    assert(tx_count==before+1 && c->advertised_window==4095 && rd16(sent+48)==4095);
    // The peer retries the original third segment; its already consumed prefix is skipped.
    segment(c,2900,1400,2800);assert(c->remote_seq==4300);
    assert(net_tcp_recv(c,out,sizeof(out),10)==105);for(int i=0;i<105;i++)assert(out[i]==(uint8_t)(4095+i));
    return 0;
}
''', [], stub_gfx=False)

    def test_e1000_dma_busy_errors_and_real_link_state(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define FSOS_CPU_H
static uint64_t irq_save(void){return 0;}
static void irq_restore(uint64_t flags){(void)flags;}
#include "net_e1000.c"
static int received;
int pci_find(uint16_t v,uint16_t d,pci_dev_t*out){(void)v;(void)d;(void)out;return -1;}
int pci_enable_device(const pci_dev_t*d){(void)d;return 0;}
uint64_t pci_bar(const pci_dev_t*d,int i,int*io,uint32_t*sz){(void)d;(void)i;(void)io;(void)sz;return 0;}
int paging_map_2m(uint64_t v,uint64_t p,uint64_t f){(void)v;(void)p;(void)f;return -1;}
void* kmalloc(size_t n){(void)n;return 0;}
void kfree(void*p){(void)p;}
void netdev_register(netdev_t*d){(void)d;}
void net_rx_frame(const void*f,int n){(void)f;assert(n==64);received++;}
int main(void){
    static uint32_t registers[0x6000/4];static e1000_txd_t tx[NTX];static e1000_rxd_t rx[NRX];static uint8_t tb[NTX*TXBUF_SZ],rb[NRX*RXBUF_SZ];
    g_mmio=registers;g_tx=tx;g_rx=rx;g_txbuf=tb;g_rxbuf=rb;registers[R_STATUS/4]=2;
    char frame[64]={0};memset(tb,0x5a,sizeof(tb));assert(e1000_send(frame,64)<0&&g_tx_cur==0&&tb[0]==0x5a);
    tx[0].status=DD;assert(e1000_send(frame,64)==0&&g_tx_cur==1&&tx[0].len==64&&registers[R_TDT/4]==1);
    rx[0].status=DD|EOP;rx[0].errors=1;rx[0].len=64;rx[1].status=DD|EOP;rx[1].len=64;
    assert(e1000_poll()==2&&received==1&&g_dev.link_up);registers[R_STATUS/4]=0;e1000_poll();assert(!g_dev.link_up);tx[1].status=DD;assert(e1000_send(frame,64)<0);
    int vmware=0,e1000e=0;for(unsigned i=0;i<sizeof(k_e1000_ids)/sizeof(k_e1000_ids[0]);i++){if(k_e1000_ids[i]==0x100f)vmware=1;if(k_e1000_ids[i]==0x10d3)e1000e=1;assert(k_e1000_ids[i]!=0x153a);}assert(vmware&&e1000e);
    return 0;
}
''', [], stub_gfx=False)

    def test_e1000_mac_eeprom_clock_and_invalid_mmio(self):
        run_c(r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define IO_H
#define FSOS_CPU_H
static uint8_t port61=2;static unsigned count_low,count_high,pit_writes;static uint32_t* fake_mmio;
static uint64_t irq_save(void){return 0;}static void irq_restore(uint64_t f){(void)f;}
static void outb(uint16_t p,uint8_t v){if(p==0x61)port61=v;if(p==0x42){if(!(pit_writes++&1))count_low=v;else count_high=v;}}
static uint8_t inb(uint16_t p){assert(p==0x61);if(port61&1){if(fake_mmio){unsigned word=(fake_mmio[0x14/4]>>8)&255;const uint16_t mac[3]={0x5452,0x1200,0x5634};assert(word<3);fake_mmio[0x14/4]|=0x10u|((uint32_t)mac[word]<<16);}return port61|0x20;}return port61;}
#include "net_e1000.c"
static uint16_t config=7;static int cfg_writes,allocated,mapped,registered;
int pci_find(uint16_t v,uint16_t d,pci_dev_t*out){memset(out,0,sizeof(*out));out->vendor=v;out->device=d;return 0;}
uint16_t pci_read16(uint8_t b,uint8_t s,uint8_t f,uint8_t o){(void)b;(void)s;(void)f;assert(o==4);return config;}
void pci_write32(uint8_t b,uint8_t s,uint8_t f,uint8_t o,uint32_t v){(void)b;(void)s;(void)f;assert(o==4 && !(v&0xffff0000u));config=(uint16_t)v;cfg_writes++;}
int pci_enable_device(const pci_dev_t*d){(void)d;config|=7;return 0;}
uint64_t pci_bar(const pci_dev_t*d,int i,int*io,uint32_t*sz){(void)d;assert(i==0 && !(config&7));*io=0;*sz=0x20000;return 0x100000000ull;}
int paging_map_2m(uint64_t v,uint64_t p,uint64_t f){(void)v;(void)p;(void)f;mapped++;return 0;}
void* kmalloc(size_t n){(void)n;allocated++;return 0;}void kfree(void*p){(void)p;}
void netdev_register(netdev_t*d){(void)d;registered++;}
void net_rx_frame(const void*f,int n){(void)f;(void)n;}
int main(void){
    uint8_t zero[6]={0},multi[6]={1,2,3,4,5,6},valid[6]={2,2,3,4,5,6};
    assert(!e1000_mac_valid(zero) && !e1000_mac_valid(multi) && e1000_mac_valid(valid));
    assert(e1000_delay_ms(10)==0 && port61==2 && (count_low|(count_high<<8))==11932);
    assert(e1000_delay_ms(0)<0 && e1000_delay_ms(51)<0);
    static uint32_t registers[0x6000/4];g_mmio=registers;fake_mmio=registers;
    assert(e1000_read_mac(0x100e)==0 && g_dev.mac[0]==0x52 && g_dev.mac[5]==0x56);
    assert(net_e1000_init()==-2 && config==7 && cfg_writes==2 && !mapped && !allocated && !registered);
    return 0;
}
''', [], stub_gfx=False)


    def test_browser_refuses_https_and_never_fakes_content(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "browser.c"
uint32_t get_ticks(void){return 0;}
void sleep_ms(uint32_t n){(void)n;}
int  net_wget(const char* u,char* o,int c,int* off,net_log_fn log){(void)u;(void)o;(void)c;(void)off;(void)log;return -1;}
int  sched_create_thread(void(*fn)(void),const char* name){(void)fn;(void)name;return 1;}
void sched_exit(void){}
int main(void){
    fprintf(stderr,"STATUS=[%s] LEN=%d STATE=%d\n",g_status,(int)b_len(g_status),g_state);
    assert(browser_url_is_https("https://example.com")==1);
    assert(browser_url_is_https("http://example.com")==0);
    assert(browser_url_is_https("example.com")==0);
    b_cpy(g_url,"http://kept.example/page");
    browser_show_unsupported("https://blocked.example");
    fprintf(stderr,"AFTER=[%s] STATE=%d URL=[%s]\n",g_status,g_state,g_url);
    assert(g_state==ST_ERROR);
    assert(strstr(g_status,"HTTPS")!=0);
    assert(strcmp(g_url,"http://kept.example/page")==0);

    g_state = ST_BLANK; g_body[0] = 0; g_errmsg[0] = 0;
    do_load("http://fail.example");
    fprintf(stderr,"LOAD_FAIL: STATE=%d BODY=[%.40s] ERR=[%s]\n",g_state,g_body,g_errmsg);
    assert(g_state == ST_ERROR);
    assert(g_state != ST_DONE);
    assert(strstr(g_body, "\xe6\x97\xa0\xe6\xb3\x95\xe8\xae\xbf\xe9\x97\xae") != 0);
    assert(strstr(g_errmsg, "\xe4\xb8\x8b\xe8\xbd\xbd\xe5\xa4\xb1\xe8\xb4\xa5") != 0);

    g_state = ST_BLANK; g_body[0] = 0;
    do_load("home");
    fprintf(stderr,"HOME: STATE=%d BODY_LEN=%d\n",g_state,(int)b_len(g_body));
    assert(g_state == ST_DONE);
    assert(b_len(g_body) > 0);
    return 0;
}
''', ['user/cjk.c', 'user/theme.c'], stub_gfx=True)


if __name__ == "__main__":
    unittest.main()

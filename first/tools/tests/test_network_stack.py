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
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestNetworkStack(unittest.TestCase):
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
    on_poll=0;assert(sent_len>54 && rd16(sent+36)==53 && rd16(sent+46)==1 && rd16(sent+48)==0);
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
static const char* response;static int response_pos,peer_phase;static uint32_t peer_seq;static char request[600];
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
    if(peer_phase==2){int left=(int)strlen(response)-response_pos;int n=left<23?left:23;peer_packet(TCP_ACK|(n==left?TCP_FIN:0),response+response_pos,n);response_pos+=n;if(n==left)peer_phase=3;return 1;}
    return 0;
}
static void begin(const char*s){configured();response=s;response_pos=peer_phase=0;on_poll=peer_poll;}
int main(void){
    char out[32];int off=-1;
    begin("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello net!");memset(out,0x5a,sizeof(out));assert(net_wget("http://10.0.2.2:8080/test",out,10,&off,0)==10);assert(!memcmp(out,"hello net!",10)&&out[10]==0x5a&&off==0);assert(strstr(request,"GET /test HTTP/1.1\r\n")&&strstr(request,"Host: 10.0.2.2:8080\r\n"));
    begin("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n5\r\n net!\r\n0\r\n\r\n");assert(net_wget("10.0.2.2/",out,10,&off,0)==10);assert(!memcmp(out,"hello net!",10));
    begin("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nshort");assert(net_wget("10.0.2.2/",out,20,0,0)<0);
    begin("HTTP/1.1 404 Missing\r\nContent-Length: 0\r\n\r\n");assert(net_wget("10.0.2.2/",out,20,0,0)<0);
    begin("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello net!");memset(out,0x5a,sizeof(out));assert(net_wget("10.0.2.2/",out,5,0,0)<0);assert(out[5]==0x5a);
    assert(net_wget("https://10.0.2.2/",out,10,0,0)<0);assert(net_set_enabled(0)==0);memset(out,0x5a,sizeof(out));assert(net_wget("http://10.0.2.2/",out,10,0,0)<0&&out[0]==0x5a);
    configured();fail_send=1;void*c=(void*)1;assert(net_tcp_connect(server_ip,80,&c,20)<0&&c==0);assert(!g_conn[0].in_use);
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
void pci_enable_device(const pci_dev_t*d){(void)d;}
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


if __name__ == "__main__":
    unittest.main()

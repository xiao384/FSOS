"""Real TCP stack lifecycle regressions, using an in-memory peer and adapter."""
import unittest

from test_gui_framework import run_c
from test_network_stack import ADAPTER


PEER = ADAPTER + r'''
static void write32(unsigned char* p,uint32_t v) {
    p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
static void peer_packet(tcp_conn_t* c,unsigned flags,const char* data,int n) {
    unsigned char t[128]={0};
    wr16(t,c->dport);wr16(t+2,c->sport);
    write32(t+4,(flags&TCP_SYN)?100:c->remote_seq);
    write32(t+8,c->local_seq);wr16(t+12,0x5000|flags);wr16(t+14,4096);
    if(n)memcpy(t+20,data,n);
    tcp_input(server_ip,t,20+n);
}
static int handshake(void) {
    for(int i=0;i<NCONN;i++) if(g_conn[i].in_use && g_conn[i].state==1)
        peer_packet(&g_conn[i],TCP_SYN|TCP_ACK,0,0);
    return 0;
}
static void restart_network(void) {
    assert(net_set_enabled(0)==0);assert(net_set_enabled(1)==0);
    arp_cache(server_ip,server_mac);
}
'''


class TestNetworkLifecycle(unittest.TestCase):
    def test_old_handle_cannot_read_or_close_replacement_connection(self):
        run_c(PEER + r'''
int main(void) {
    configured();on_poll=handshake;
    for(int attempt=0;attempt<100;attempt++) {
        void *old=0,*fresh=0;
        assert(net_tcp_connect(server_ip,80,&old,100)==0);
        peer_packet(old,TCP_ACK|TCP_PSH,"old-data",8);
        restart_network();
        assert(((tcp_conn_t*)old)->in_use && ((tcp_conn_t*)old)->state==-1);
        assert(net_tcp_connect(server_ip,80,&fresh,100)==0 && old!=fresh);
        assert(((tcp_conn_t*)old)->sport!=((tcp_conn_t*)fresh)->sport);
        peer_packet(fresh,TCP_ACK|TCP_PSH,"new-response",12);
        peer_packet(old,TCP_ACK|TCP_PSH,"late-old",8);
        char out[32]={0};
        assert(net_tcp_recv(old,out,sizeof(out),100)==-1 && out[0]==0);
        assert(net_tcp_send(old,"old",3)==-1);
        net_tcp_close(old);
        assert(net_tcp_recv(fresh,out,sizeof(out),100)==12);
        assert(!memcmp(out,"new-response",12));
        assert(net_tcp_send(fresh,"live",4)==4);
        net_tcp_close(fresh);
        for(int i=0;i<NCONN;i++) assert(!g_conn[i].in_use);
    }
    return 0;
}
''', [], stub_gfx=False)

    def test_full_failed_table_waits_for_owners_then_recovers(self):
        run_c(PEER + r'''
int main(void) {
    configured();on_poll=handshake;
    void* owners[NCONN];
    for(int i=0;i<NCONN;i++) assert(net_tcp_connect(server_ip,80+i,&owners[i],100)==0);
    restart_network();void* next=(void*)1;
    assert(net_tcp_connect(server_ip,80,&next,100)==-1 && !next);
    net_tcp_close(owners[0]);
    assert(net_tcp_connect(server_ip,80,&next,100)==0);
    char out[8];
    for(int i=1;i<NCONN;i++) {
        assert(net_tcp_recv(owners[i],out,sizeof(out),10)==-1);
        net_tcp_close(owners[i]);
    }
    assert(net_tcp_send(next,"ok",2)==2);net_tcp_close(next);
    for(int i=0;i<NCONN;i++) assert(!g_conn[i].in_use);
    assert(net_tcp_recv(next,out,sizeof(out),10)==-1);
    assert(net_tcp_recv((void*)1,out,sizeof(out),10)==-1);
    net_tcp_close((void*)1);
    return 0;
}
''', [], stub_gfx=False)

    def test_reset_during_unpublished_handshake_releases_slot(self):
        run_c(PEER + r'''
static int disable_during_connect(void) { on_poll=0;net_set_enabled(0);return 0; }
int main(void) {
    configured();on_poll=disable_during_connect;void* conn=(void*)1;
    assert(net_tcp_connect(server_ip,80,&conn,100)==-1 && !conn);
    for(int i=0;i<NCONN;i++) assert(!g_conn[i].in_use);
    restart_network();on_poll=handshake;
    assert(net_tcp_connect(server_ip,80,&conn,100)==0);net_tcp_close(conn);
    return 0;
}
''', [], stub_gfx=False)

    def test_send_stops_after_link_reset_in_between_chunks(self):
        run_c(PEER + r'''
static int reset_during_send(void) { on_poll=0;restart_network();return 0; }
int main(void) {
    configured();on_poll=handshake;void* conn=0;
    assert(net_tcp_connect(server_ip,80,&conn,100)==0);
    char out[3000]={0};on_poll=reset_during_send;
    assert(net_tcp_send(conn,out,sizeof(out))==1400);
    assert(net_tcp_send(conn,out,1)==-1);net_tcp_close(conn);
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()

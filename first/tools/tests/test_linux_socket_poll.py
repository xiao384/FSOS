"""Real Linux socket dispatcher and TCP state-machine readiness regressions."""
import unittest
from test_gui_framework import run_c
from test_linux_socket_abi import ADAPTER
from test_network_lifecycle import PEER


class TestLinuxSocketPoll(unittest.TestCase):
    def test_poll_invalid_negative_and_event_masks(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init(); int fd=linux_socket_begin(41,2,1,0,0,0,0);
    uint8_t peer[16]={2,0,0,22,10,0,2,2};
    assert(!linux_socket_begin(42,fd,ptr(peer),16,0,0,0));
    linux_pollfd_t p[3]={{-1,5,99},{fd,1,99},{LINUX_FD_MAX,0,99}};
    assert(linux_socket_begin(7,ptr(p),3,0,0,0,0)==1);
    assert(p[0].revents==0 && p[1].revents==0 && p[2].revents==32);
    p[1].events=4;
    assert(linux_socket_begin(7,ptr(p),2,0,0,0,0)==1 && p[1].revents==4);
    g_net_poll_events=24;p[1].events=0;
    assert(linux_socket_begin(7,ptr(p),2,0,0,0,0)==1 && p[1].revents==24);
    return 0;
}
""", [], stub_gfx=False)

    def test_poll_waits_for_data_timeout_and_clock_wrap(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();int fd=linux_socket_begin(41,2,1,0,0,0,0);
    uint8_t peer[16]={2,0,0,22,10,0,2,2};
    assert(!linux_socket_begin(42,fd,ptr(peer),16,0,0,0));
    linux_pollfd_t p={fd,1,99};g_ready_after=6;
    assert(linux_socket_begin(7,ptr(&p),1,100,0,0,0)==1);
    assert(p.revents==1 && g_socket_ticks==6);
    g_ready_after=0;g_net_poll_events=4;g_socket_ticks=0xfffffffcu;
    assert(linux_socket_begin(7,ptr(&p),1,7,0,0,0)==0);
    assert(!p.revents && g_socket_ticks==3);
    assert(linux_socket_begin(7,0,0,5,0,0,0)==0 && g_socket_ticks==8);
    return 0;
}
""", [], stub_gfx=False)

    def test_ppoll_validates_timespec_mask_and_writable_output(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();int64_t ts[2]={0,1};uint64_t mask=0;
    assert(linux_socket_begin(271,0,0,ptr(ts),0,0,0)==0 && g_socket_ticks==1);
    ts[0]=-1;assert((int64_t)linux_socket_begin(271,0,0,ptr(ts),0,0,0)==-22);
    ts[0]=0;ts[1]=1000000000;
    assert((int64_t)linux_socket_begin(271,0,0,ptr(ts),0,0,0)==-22);
    ts[1]=0;
    assert((int64_t)linux_socket_begin(271,0,0,ptr(ts),ptr(&mask),4,0)==-22);
    assert((int64_t)linux_socket_begin(271,0,0,ptr(ts),ptr(&mask),8,0)==-95);
    linux_pollfd_t p={-1,0,123};g_readonly=&p;
    assert((int64_t)linux_socket_begin(7,ptr(&p),1,0,0,0,0)==-14 && p.revents==123);
    assert((int64_t)linux_socket_begin(7,ptr(&p),LINUX_FD_MAX+1,0,0,0,0)==-22);
    return 0;
}
""", [], stub_gfx=False)

    def test_select_and_pselect6_sets_count_timeout_and_validation(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();int fd=linux_socket_begin(41,2,1,0,0,0,0);
    uint8_t peer[16]={2,0,0,22,10,0,2,2};
    assert(!linux_socket_begin(42,fd,ptr(peer),16,0,0,0));
    uint64_t readset=1ull<<fd,writeset=readset;int64_t tv[2]={0,0};
    g_net_poll_events=5;
    assert(linux_socket_begin(23,fd+1,ptr(&readset),ptr(&writeset),0,ptr(tv),0)==2);
    assert(readset==(1ull<<fd) && writeset==readset);
    g_net_poll_events=4;readset=1ull<<fd;writeset=0;tv[1]=5000;
    assert(linux_socket_begin(23,fd+1,ptr(&readset),0,0,ptr(tv),0)==0);
    assert(!readset && !tv[0] && !tv[1] && g_socket_ticks==5);
    readset=2;assert((int64_t)linux_socket_begin(23,2,ptr(&readset),0,0,ptr(tv),0)==-9);
    readset=1;g_readonly=&readset;
    assert((int64_t)linux_socket_begin(23,1,ptr(&readset),0,0,ptr(tv),0)==-14 && readset==1);
    g_readonly=0;int64_t ts[2]={0,1};uint64_t mask_args[2]={0,8};
    assert(linux_socket_begin(270,0,0,0,0,ptr(ts),ptr(mask_args))==0 && g_socket_ticks==6);
    uint64_t mask=0;mask_args[0]=ptr(&mask);
    assert((int64_t)linux_socket_begin(270,0,0,0,0,0,ptr(mask_args))==-95);
    return 0;
}
""", [], stub_gfx=False)

    def test_descriptor_flags_and_socketpair_output_permissions(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();g_test_ctx.fd_flags[0]=99;g_test_ctx.fd_status[0]=99;
    assert((int64_t)linux_socket_begin(41,2,1,17,0,0,0)==-93);
    assert(g_test_ctx.fds[0]==LINUX_FD_NONE);
    int fd=linux_socket_begin(41,2,1|0x80000,0,0,0,0);
    assert(fd==0 && g_test_ctx.fd_flags[fd]==1 && g_test_ctx.fd_status[fd]==0);
    int pair[2]={123,456};g_readonly=pair;
    assert((int64_t)linux_socket_begin(53,1,1,0,ptr(pair),0,0)==-14);
    assert(pair[0]==123 && pair[1]==456);no_unix_allocations();
    g_readonly=0;assert(!linux_socket_begin(53,1,1|0x80000,0,ptr(pair),0,0));
    assert(g_test_ctx.fd_flags[pair[0]]==1 && g_test_ctx.fd_flags[pair[1]]==1);
    return 0;
}
""", [], stub_gfx=False)

    def test_nonblocking_connect_error_option_and_receive(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();int fd=linux_socket_begin(41,2,1|0x800,0,0,0,0),v=g_test_ctx.fds[fd];
    assert(linux_socket_fcntl(v,3,0)==0x802);
    uint8_t peer[16]={2,0,0,22,10,0,2,2};
    assert((int64_t)linux_socket_begin(42,fd,ptr(peer),16,0,0,0)==-115);
    assert(linux_socket_poll(v,5)==0);
    assert((int64_t)linux_socket_begin(42,fd,ptr(peer),16,0,0,0)==-114);
    char b[4];assert(linux_socket_write(v,"x",1)==-11);
    g_net_poll_events=4;assert(linux_socket_poll(v,5)==4);
    assert(linux_socket_read(v,b,4)==-11 && g_recv_timeout==0);
    assert(linux_socket_read(v,b,0)==0 && linux_socket_write(v,b,0)==0);
    int error=123;uint32_t len=4;
    assert(!linux_socket_begin(55,fd,1,4,ptr(&error),ptr(&len),0) && error==0 && len==4);
    g_net_poll_events=24;g_net_error=104;
    g_readonly=&error;
    assert((int64_t)linux_socket_begin(55,fd,1,4,ptr(&error),ptr(&len),0)==-14);
    g_readonly=0;
    assert(!linux_socket_begin(55,fd,1,4,ptr(&error),ptr(&len),0) && error==104);
    assert(!linux_socket_begin(55,fd,1,4,ptr(&error),ptr(&len),0) && error==0);
    assert(!linux_socket_fcntl(v,4,0) && linux_socket_fcntl(v,3,0)==2);
    return 0;
}
""", [], stub_gfx=False)

    def test_socket_address_option_lengths_and_zero_values(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();int fd=linux_socket_begin(41,2,1,0,0,0,0);
    uint8_t peer[16]={2,0,0,22,10,0,2,2};
    assert((int64_t)linux_socket_begin(42,fd,ptr(peer),8,0,0,0)==-22);
    peer[0]=10;assert((int64_t)linux_socket_begin(42,fd,ptr(peer),16,0,0,0)==-97);
    peer[0]=2;assert(!linux_socket_begin(42,fd,ptr(peer),16,0,0,0));
    uint8_t out[20];memset(out,0x5a,sizeof(out));uint32_t len=5;
    assert(!linux_socket_begin(52,fd,ptr(out),ptr(&len),0,0,0));
    assert(len==16 && !memcmp(out,peer,5) && out[5]==0x5a);
    len=16;assert(!linux_socket_begin(51,fd,ptr(out),ptr(&len),0,0,0));
    assert(out[0]==2 && out[1]==0 && out[2]==0x80 && out[3]==0 && out[7]==15);
    int opt=1;assert(!linux_socket_begin(54,fd,1,2,ptr(&opt),4,0));
    opt=0;assert(!linux_socket_begin(54,fd,1,2,ptr(&opt),4,0));
    len=4;opt=99;assert(!linux_socket_begin(55,fd,1,2,ptr(&opt),ptr(&len),0) && opt==0);
    assert((int64_t)linux_socket_begin(54,fd,1,2,ptr(&opt),3,0)==-22);
    assert((int64_t)linux_socket_begin(54,fd,1,2,0,4,0)==-14);
    g_readonly=&len;memset(out,0x5a,sizeof(out));
    assert((int64_t)linux_socket_begin(52,fd,ptr(out),ptr(&len),0,0,0)==-14 && out[0]==0x5a);
    return 0;
}
""", [], stub_gfx=False)

    def test_unix_poll_preserves_data_and_handles_full_buffer_and_eof(self):
        run_c(ADAPTER + r"""
int main(void) {
    ctx_init();int pair[2];assert(!linux_socket_begin(53,1,1,0,ptr(pair),0,0));
    int a=g_test_ctx.fds[pair[0]],b=g_test_ctx.fds[pair[1]];
    linux_pollfd_t p[2]={{pair[0],5,0},{pair[1],5,0}};
    assert(linux_socket_begin(7,ptr(p),2,0,0,0,0)==2 && p[0].revents==4 && p[1].revents==4);
    char bytes[LINUX_UNIX_BUF_SIZE];memset(bytes,'x',sizeof(bytes));
    assert(linux_socket_write(a,bytes,sizeof(bytes))==LINUX_UNIX_BUF_SIZE-1);
    assert(linux_socket_poll(a,5)==0 && linux_socket_poll(b,5)==5);
    for(int i=0;i<3;i++) assert(linux_socket_poll(b,1)==1);
    linux_socket_close(a);g_test_ctx.fds[pair[0]]=LINUX_FD_NONE;
    assert(linux_socket_poll(b,5)==17);
    assert(linux_socket_read(b,bytes,sizeof(bytes))==LINUX_UNIX_BUF_SIZE-1);
    assert(linux_socket_poll(b,5)==17 && linux_socket_read(b,bytes,1)==0);
    return 0;
}
""", [], stub_gfx=False)


class TestTcpAsyncReadiness(unittest.TestCase):
    def test_actual_tcp_pending_data_fin_and_reset_without_consumption(self):
        run_c(PEER + r"""
int main(void) {
    configured();void* conn=0;uint32_t start=ticks;
    assert(!net_tcp_connect_start(server_ip,22,&conn) && conn && ticks==start);
    assert(net_tcp_poll(conn)==0);
    peer_packet(conn,TCP_SYN|TCP_ACK,0,0);assert(net_tcp_poll(conn)==4);
    peer_packet(conn,TCP_ACK|TCP_PSH,"SSH-2.0-fixture",15);
    for(int i=0;i<3;i++) assert(net_tcp_poll(conn)==5);
    char out[40];assert(net_tcp_recv(conn,out,sizeof(out),0)==15 && !memcmp(out,"SSH-2.0-fixture",15));
    assert(net_tcp_poll(conn)==4);
    peer_packet(conn,TCP_ACK|TCP_PSH|TCP_FIN,"end",3);
    assert(net_tcp_poll(conn)==17 && net_tcp_recv(conn,out,sizeof(out),0)==3);
    assert(net_tcp_poll(conn)==17 && net_tcp_recv(conn,out,sizeof(out),0)==0);
    net_tcp_close(conn);assert(net_tcp_poll(conn)==24);
    assert(!net_tcp_connect_start(server_ip,22,&conn));
    peer_packet(conn,TCP_RST,0,0);assert(net_tcp_poll(conn)==24 && net_tcp_error(conn)==111);
    net_tcp_close(conn);return 0;
}
""", [], stub_gfx=False)

    def test_async_arp_does_not_wait_and_connection_timeout_survives_clock_wrap(self):
        run_c(PEER + r"""
int main(void) {
    configured();memset(g_arp,0,sizeof(g_arp));ticks=0xfffffff0u;
    void* conn=0;uint32_t before=ticks;
    assert(!net_tcp_connect_start(server_ip,22,&conn) && ticks==before);
    assert(((tcp_conn_t*)conn)->state==3 && net_tcp_poll(conn)==0);
    assert(rd16(sent+12)==0x806);
    arp_cache(server_ip,server_mac);net_poll();
    assert(((tcp_conn_t*)conn)->state==1 && rd16(sent+12)==0x800 && ticks==before);
    ticks+=5000;net_poll();assert(net_tcp_poll(conn)==24 && net_tcp_error(conn)==110);
    assert(((tcp_conn_t*)conn)->in_use); // caller still owns the failed handle
    net_tcp_close(conn);return 0;
}
""", [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()

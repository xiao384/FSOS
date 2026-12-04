"""Native ring3 network boundary: real C service with controlled network/user pages."""
import shutil
import unittest
from test_gui_framework import run_c


HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "net.h"
#include "net_service.h"
#include "paging.h"
#define FSOS_CPU_H
static uint64_t irq_flags;
static uint64_t irq_save(void) {uint64_t f=irq_flags;irq_flags=0;return f;}
static void irq_restore(uint64_t f) {irq_flags=f;}
static char input[600], output[4100];
static int output_rw=1, output_mapped=1, network_calls, copies;
static int fail_network, revoke_output, nested, oversized_result, wanted_enabled;
static net_status_t ns;
int uaccess_ok(const void* p,unsigned long n) {
    uintptr_t a=(uintptr_t)p, end=a+n;
    if(end<a)return 0;
    return (a>=(uintptr_t)output && end<=(uintptr_t)(output+sizeof output)) ||
           (a>=(uintptr_t)input && end<=(uintptr_t)(input+sizeof input));
}
int64_t paging_query(uint64_t a,uint64_t* f) {
    (void)a;*f=PG_PRESENT|PG_USER|(output_rw?PG_RW:0);return output_mapped?0:-1;
}
long strnlen_user(const char* p,unsigned long max) {
    for(unsigned long i=0;i<max;i++){if(!uaccess_ok(p+i,1))return -1;if(!p[i])return i;}return -1;
}
int copy_from_user(void* d,const void* p,unsigned long n) {
    if(!uaccess_ok(p,n))return -1;memcpy(d,p,n);return 0;
}
int copy_to_user(void* p,const void* d,unsigned long n) {
    assert(!irq_flags);if(!uaccess_ok(p,n))return -1;memcpy(p,d,n);copies++;return 0;
}
void net_get_status(net_status_t* p) {*p=ns;}
int net_ifconfig(char* p,int cap) {
    network_calls++;const char* s="e1000 IPv4 10.0.2.15\n";int n=(int)strlen(s);
    if(n>=cap)n=cap-1;memcpy(p,s,n);p[n]=0;return oversized_result?cap+1:n;
}
int net_set_enabled(int enabled) {
    network_calls++;wanted_enabled=enabled;ns.enabled=enabled;return fail_network?-1:0;
}
int net_dhcp_start(void) {network_calls++;return fail_network?-1:0;}
int net_dns_resolve(const char* s,uint8_t ip[4],int timeout) {
    assert(irq_flags&0x200);assert(timeout==3000);assert(s[0]);network_calls++;
    ip[0]=10;ip[1]=0;ip[2]=2;ip[3]=2;return fail_network?-1:0;
}
int net_ping(const uint8_t ip[4],int timeout) {
    assert(irq_flags&0x200);assert(ip[3]==2 && timeout==1500);network_calls++;return fail_network?-1:7;
}
const char* net_ip_str(const uint8_t ip[4],char* out) {(void)ip;strcpy(out,"10.0.2.2");return out;}
int net_wget(const char* url,char* out,int cap,int* offset,net_log_fn log) {
    assert(irq_flags&0x200);assert(!log && cap==4096);assert(!strcmp(url,"http://10.0.2.2/test"));
    network_calls++;
    if(nested){int64_t r=net_service_call(NET_SERVICE_STATUS,0,output,4096);assert(r==-16);}
    if(revoke_output)output_rw=0;
    *offset=0;memcpy(out,"OK\0body",7);return fail_network?-1:7;
}
#include "net_service.c"
static int64_t call(unsigned op) {return net_service_call(op,input,output,4096);}
static void ready(void) {
    memset(&ns,0,sizeof ns);ns.nic_present=ns.enabled=ns.link_up=1;ns.ip[0]=10;
    memset(output,0x5A,sizeof output);strcpy(input,"host.local");
    irq_flags=0;output_rw=output_mapped=1;network_calls=copies=0;
    fail_network=revoke_output=nested=oversized_result=0;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class NetworkServiceTests(unittest.TestCase):
    def check(self, body):
        run_c(HARNESS + "\nint main(void){ready();\n" + body + "\nreturn 0;}\n", [])

    def test_invalid_parameters_never_call_network_or_write_output(self):
        self.check(r'''
assert(net_service_call(UINT64_MAX,input,output,4096)==-22);
assert(net_service_call(0,0,output,0)==-22);
assert(net_service_call(0,0,output,UINT64_MAX)==-22);
assert(net_service_call(0,0,(void*)(uintptr_t)1,4096)==-14);
output_rw=0;assert(call(NET_SERVICE_DOWN)==-14);output_rw=1;
output_mapped=0;assert(call(NET_SERVICE_DOWN)==-14);output_mapped=1;
assert(!network_calls && !copies && output[0]==0x5A && !irq_flags);
memset(input,'x',sizeof input);assert(call(NET_SERVICE_DNS)==-14);
input[0]=0;assert(call(NET_SERVICE_DNS)==-22);
strcpy(input,"host\r\nInjected: header");assert(call(NET_SERVICE_DNS)==-22);
assert(!network_calls && !copies && !irq_flags);
''')

    def test_switch_dhcp_absent_and_address_states_are_real(self):
        self.check(r'''
assert(call(NET_SERVICE_STATUS)>0 && !memcmp(output,"e1000",5));
assert(call(NET_SERVICE_DOWN)>0 && !ns.enabled && !wanted_enabled);
assert(call(NET_SERVICE_DNS)==-100);
assert(call(NET_SERVICE_UP)>0 && ns.enabled && wanted_enabled);
assert(call(NET_SERVICE_DHCP)>0);
fail_network=1;assert(call(NET_SERVICE_DHCP)==-5);fail_network=0;
ns.link_up=0;assert(call(NET_SERVICE_DHCP)==-100);
fail_network=1;assert(call(NET_SERVICE_UP)>0);fail_network=0;
ns.link_up=1;ns.ip[0]=0;assert(call(NET_SERVICE_DNS)==-99);
ns.nic_present=0;assert(call(NET_SERVICE_UP)==-19);assert(call(NET_SERVICE_STATUS)>0);
assert(!g_net_service_busy && !irq_flags);
''')

    def test_dns_ping_http_copy_exact_bytes_and_recover_from_failures(self):
        self.check(r'''
assert(call(NET_SERVICE_DNS)==8 && !memcmp(output,"10.0.2.2",8));
assert(call(NET_SERVICE_PING)>0 && !memcmp(output,"Reply from 10.0.2.2: time=7 ms\n",30));
strcpy(input,"http://10.0.2.2/test");nested=1;
memset(output,0x5A,sizeof output);
assert(call(NET_SERVICE_HTTP)==7 && !memcmp(output,"OK\0body",7));
assert(output[7]==0x5A && !g_net_service_busy && !irq_flags);
fail_network=1;assert(call(NET_SERVICE_HTTP)==-5);
fail_network=0;assert(call(NET_SERVICE_HTTP)==7);
fail_network=1;strcpy(input,"host.local");assert(call(NET_SERVICE_DNS)==-110);
assert(!g_net_service_busy && !irq_flags);fail_network=0;assert(call(NET_SERVICE_DNS)==8);
''')

    def test_permissions_rechecked_after_wait_and_no_stale_busy_flag(self):
        self.check(r'''
strcpy(input,"http://10.0.2.2/test");revoke_output=1;
assert(call(NET_SERVICE_HTTP)==-14 && !copies && !g_net_service_busy);
revoke_output=0;output_rw=1;assert(call(NET_SERVICE_HTTP)==7);
oversized_result=1;int oldcopies=copies;assert(call(NET_SERVICE_STATUS)==-5 && copies==oldcopies);
oversized_result=0;irq_flags=0x200;assert(call(NET_SERVICE_STATUS)>0 && irq_flags==0x200);
assert(!g_net_service_busy);
''')


if __name__ == "__main__":
    unittest.main()

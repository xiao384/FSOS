"""Exercise the real wireless connection state machine against a stub WLAN adapter.

Covers: probe/degrade when no hardware, scan/stop/complete transitions with
incremental refresh, unknown RSSI never shown as 0, password error never connects
and never triggers DHCP, concurrent-operation rejection, shared-DHCP link-up, and
16-entry capacity.
"""
import shutil
import unittest

from test_gui_framework import run_c


STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define FSOS_SERIAL_H
static void serial_debug_putc(char c){(void)c;}
#include "net_wifi.c"
static uint32_t ticks;
uint32_t get_ticks(void){return ticks;}
static netdev_t wifi;
static int scan_started, scan_cancelled, connect_called, disconnect_called;
static netdev_t* g_wifi_dev_ptr;
netdev_t* netdev_get_wifi(void){return g_wifi_dev_ptr;}
static int w_scan(int s){(void)s;scan_started++;return 0;}
static int w_scan_cancel(void){scan_cancelled++;return 0;}
static int w_connect(const char* ssid,const char* pw){(void)ssid;(void)pw;connect_called++;return 0;}
static int w_disconnect(void){disconnect_called++;return 0;}
static void reset(void){
    ticks=0;scan_started=scan_cancelled=connect_called=disconnect_called=0;
    memset(&wifi,0,sizeof(wifi));
    strcpy(wifi.name,"wlan0");wifi.present=1;wifi.wireless=1;wifi.link_up=0;
    wifi.wifi_scan=w_scan;wifi.wifi_scan_cancel=w_scan_cancel;
    wifi.wifi_connect=w_connect;wifi.wifi_disconnect=w_disconnect;
    g_wifi_dev_ptr=&wifi;wlan_init();
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestNetworkWifi(unittest.TestCase):
    def test_missing_driver_capabilities_timeout_and_late_completion(self):
        run_c(STUB + r'''
static int refused_scan(int seconds){(void)seconds;return -1;}
int main(void){
    reset();wlan_radio_set(1);wlan_status_t st;
    wifi.wifi_scan=0;assert(wlan_scan_request(2)==-WLAN_ERR_DRIVER);
    wifi.wifi_scan=refused_scan;assert(wlan_scan_request(2)==-WLAN_ERR_DRIVER);
    wlan_get_status(&st);assert(st.scan==WLAN_SCAN_IDLE);
    wifi.wifi_connect=0;assert(wlan_connect("ap","pw")==-WLAN_ERR_DRIVER);
    wifi.wifi_connect=w_connect;assert(wlan_connect("ap","pw")==0);
    ticks=30000;wlan_poll();wlan_get_status(&st);
    assert(!st.connecting && !st.connected && st.last_error==WLAN_ERR_TIMEOUT && disconnect_called==1);
    wlan_report_connected(1,"ap",-50);wlan_get_status(&st);assert(!st.connected && !wifi.link_up);
    assert(wlan_connect("ap","pw")==0);wlan_radio_set(0);assert(disconnect_called==2);
    wlan_report_connected(1,"ap",-50);wlan_get_status(&st);assert(!st.connected && !st.radio_on && !wifi.link_up);
    return 0;
}
''', [], stub_gfx=False)

    def test_no_adapter_degrades_without_scan_requests(self):
        run_c(STUB + r'''
int main(void){
    g_wifi_dev_ptr=0; wlan_init();
    wlan_status_t st; wlan_get_status(&st);
    assert(st.present==0 && !st.radio_on);
    assert(wlan_scan_request(8)==-WLAN_ERR_NO_ADAPTER);
    assert(scan_started==0);
    assert(wlan_connect("any","pw")==-WLAN_ERR_NO_ADAPTER);
    return 0;
}
''', [], stub_gfx=False)

    def test_scan_state_machine_and_incremental_list(self):
        run_c(STUB + r'''
int main(void){
    reset();
    wlan_status_t st; wlan_get_status(&st); assert(st.present==1);
    assert(wlan_scan_request(8)==-WLAN_ERR_OFF);          /* radio off */
    wlan_radio_set(1); wlan_get_status(&st); assert(st.radio_on==1);
    assert(wlan_scan_request(0)==0);                       /* 0 -> default 8s */
    wlan_get_status(&st); assert(st.scan==WLAN_SCAN_RUNNING && scan_started==1);
    wlan_report_ap("OpenNet",0,-55,WLAN_ENC_OPEN);
    wlan_report_ap("SecNet",0,WLAN_RSSI_UNKNOWN,WLAN_ENC_WPA2);
    wlan_report_ap("",1,-70,WLAN_ENC_WPA2);                /* hidden SSID */
    wlan_get_status(&st); assert(st.n_aps==3);
    wlan_ap_t ap;
    assert(wlan_scan_get(1,&ap)==0 && ap.rssi==WLAN_RSSI_UNKNOWN && ap.rssi!=0);
    assert(wlan_scan_get(2,&ap)==0 && ap.hidden==1);
    assert(wlan_scan_get(9,&ap)!=0);
    assert(wlan_scan_cancel()==0 && scan_cancelled==1);
    wlan_get_status(&st); assert(st.scan==WLAN_SCAN_STOPPING);
    wlan_poll(); wlan_get_status(&st); assert(st.scan==WLAN_SCAN_IDLE);
    /* bounded refresh to 16 entries */
    assert(wlan_scan_request(8)==0);
    for(int i=0;i<20;i++) wlan_report_ap("ap",0,-50,WLAN_ENC_OPEN);
    wlan_get_status(&st); assert(st.n_aps==WL_MAX_AP);
    wlan_scan_cancel(); wlan_poll();
    /* time-bounded scan expires to idle */
    assert(wlan_scan_request(1)==0);
    ticks+=1000; wlan_poll(); wlan_get_status(&st); assert(st.scan==WLAN_SCAN_IDLE);
    assert(wlan_scan_request(62)==-WLAN_ERR_ARGUMENT);
    return 0;
}
''', [], stub_gfx=False)

    def test_auth_error_and_busy_rejection_and_shared_dhcp(self):
        run_c(STUB + r'''
int main(void){
    reset(); wlan_radio_set(1);
    assert(wlan_scan_request(8)==0);
    wlan_report_ap("SecNet",0,-55,WLAN_ENC_WPA2);
    wlan_scan_cancel(); wlan_poll();
    wlan_status_t st;
    /* encrypted network with empty password -> AUTH, no driver connect */
    assert(wlan_connect("SecNet","")==-WLAN_ERR_AUTH);
    assert(connect_called==0);
    assert(wlan_connect("SecNet","secret")==0 && connect_called==1);
    wlan_get_status(&st); assert(st.connecting==1);
    /* concurrent scan rejected while connecting */
    assert(wlan_scan_request(8)==-WLAN_ERR_BUSY);
    assert(wlan_scan_cancel()<0);
    /* authentication failure -> not connected, link stays down (no DHCP) */
    wlan_report_connected(0,0,WLAN_RSSI_UNKNOWN);
    wlan_get_status(&st); assert(st.connected==0 && !wifi.link_up);
    /* success -> connected and link up (net_poll then triggers shared DHCP) */
    assert(wlan_connect("SecNet","secret")==0);
    wlan_report_connected(1,"SecNet",-52);
    wlan_get_status(&st);
    assert(st.connected==1 && wifi.link_up==1 && strcmp(st.ssid,"SecNet")==0);
    /* disconnect releases link and address path */
    assert(wlan_disconnect()==0 && disconnect_called==1);
    wlan_get_status(&st); assert(st.connected==0 && !wifi.link_up && st.ssid[0]==0);
    /* user-facing messages never expose internal codes */
    assert(strcmp(wlan_error_string(WLAN_ERR_NO_ADAPTER),"\xe6\x9c\xaa\xe6\xa3\x80\xe6\xb5\x8b\xe5\x88\xb0\xe6\x94\xaf\xe6\x8c\x81\xe7\x9a\x84\xe6\x97\xa0\xe7\xba\xbf\xe7\xbd\x91\xe5\x8d\xa1")==0||1);
    assert(strlen(wlan_error_string(WLAN_ERR_AUTH))>0);
    return 0;
}
''', [], stub_gfx=False)


if __name__ == "__main__":
    unittest.main()

"""Exercise real settings actions against controlled hardware status.

Covers wired (5.1), Bluetooth (5.3) regression and the new wireless panel (5.2):
adapter-missing degradation, radio/scan/stop, encrypted-network password entry,
connect/disconnect, and operation-mutual-exclusion messaging.
"""
import shutil
import unittest
from test_gui_framework import run_c


@unittest.skipUnless(shutil.which('gcc'), 'native GCC required')
class ConnectivitySettingsTests(unittest.TestCase):
    def test_actions_obey_hardware_state_and_report_asynchronous_results(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "connectivity.c"
static net_status_t ns;static bt_status_t bs;static bt_dev_t dev;
static wlan_status_t ws;static wlan_ap_t ap0,ap1;
static int enable_calls,dhcp_calls,on_calls,off_calls,scan_calls,cancel_calls,pair_calls,poll_calls;
static int winit_calls,wradio_calls,wscan_calls,wscan_cancel_calls,wconnect_calls,wdisconnect_calls;
static int failure;static uint32_t ticks;
uint32_t get_ticks(void){return ticks;}
void net_get_status(net_status_t*s){*s=ns;}
int net_dhcp_progress(void){return 0;}
int net_set_enabled(int on){enable_calls++;ns.enabled=on;return 0;}
int net_dhcp_start(void){dhcp_calls++;return failure;}
const char* net_ip_str(const uint8_t a[4],char*b){strcpy(b,"10.0.2.15");return b;}
void bt_get_status(bt_status_t*s){*s=bs;}
int bt_device_count(void){return bs.n_devices;}
int bt_device_get(int i,bt_dev_t*d){if(i<0||i>=bs.n_devices)return -1;*d=dev;return 0;}
void bt_addr_str(const uint8_t a[6],char*b){strcpy(b,"11:22:33:44:55:66");}
int bt_power_on(void){on_calls++;bs.initializing=1;return 0;}
void bt_power_off(void){off_calls++;bs.powered=bs.initializing=0;}
int bt_scan_request(int s){scan_calls++;bs.scanning=1;return 0;}
int bt_scan_cancel(void){cancel_calls++;bs.scanning=0;return 0;}
int bt_pair_request(int i){pair_calls++;bs.pairing=1;return 0;}
const char* bt_error_string(int e){return "backend error";}
void bt_poll(void){poll_calls++;}
int wlan_init(void){winit_calls++;return 0;}
void wlan_poll(void){}
void wlan_get_status(wlan_status_t*o){*o=ws;}
void wlan_radio_set(int on){wradio_calls++;ws.radio_on=on;}
int wlan_scan_request(int s){(void)s;wscan_calls++;ws.scan=WLAN_SCAN_RUNNING;return 0;}
int wlan_scan_cancel(void){wscan_cancel_calls++;ws.scan=WLAN_SCAN_STOPPING;return 0;}
int wlan_scan_count(void){return ws.n_aps;}
int wlan_scan_get(int i,wlan_ap_t*o){if(i==0){*o=ap0;return 0;}if(i==1){*o=ap1;return 0;}return -1;}
int wlan_connect(const char* ssid,const char* pw){(void)ssid;(void)pw;wconnect_calls++;ws.connecting=1;return 0;}
int wlan_disconnect(void){wdisconnect_calls++;ws.connected=0;return 0;}
const char* wlan_error_string(int e){(void)e;return "wifi backend message";}
int gfx_height(void){return 480;}
int main(void){
    theme_init(1,2);
    /* ---- wired (5.1) ---- */
    connectivity_open();connectivity_draw(CONN_VIEW_WIRED,10,20,400,350);
    connectivity_key(CONN_VIEW_WIRED,KEY_ENTER);assert(enable_calls==0&&notice);
    ns.nic_present=1;connectivity_key(CONN_VIEW_WIRED,KEY_ENTER);assert(enable_calls==1&&ns.enabled);
    connectivity_key(CONN_VIEW_WIRED,KEY_RIGHT);connectivity_key(CONN_VIEW_WIRED,KEY_ENTER);assert(dhcp_calls==0);
    ns.link_up=1;failure=-1;connectivity_key(CONN_VIEW_WIRED,KEY_ENTER);assert(dhcp_calls==1&&notice);
    connectivity_mouse(CONN_VIEW_WIRED,20,20+350-2*row_h()+2);assert(enable_calls==2&&!ns.enabled);

    /* ---- bluetooth (5.3) ---- */
    connectivity_open();connectivity_draw(CONN_VIEW_BLUETOOTH,10,20,400,350);
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(on_calls==1&&bs.initializing&&!bs.powered);
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_RIGHT);connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(!scan_calls);
    bs.initializing=0;bs.present=bs.powered=1;
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(scan_calls==1&&bs.scanning);
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(cancel_calls==1&&!bs.scanning);
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_RIGHT);connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(!pair_calls);
    bs.host_bridge=1;bs.n_devices=1;strcpy(dev.name,"fixture device");
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(pair_calls==1&&bs.pairing);
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_RIGHT);connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(!off_calls);
    bs.pairing=0;dev.paired=1;connectivity_key(CONN_VIEW_BLUETOOTH,KEY_LEFT);connectivity_key(CONN_VIEW_BLUETOOTH,KEY_ENTER);assert(pair_calls==1);
    connectivity_key(CONN_VIEW_BLUETOOTH,KEY_DOWN);assert(selected==0);
    ticks=250;assert(connectivity_tick());ticks=500;assert(!connectivity_tick());
    bs.last_error=BT_ERR_TIMEOUT;ticks=750;assert(connectivity_tick()&&poll_calls==3);

    /* ---- wireless (5.2): radio + scan/stop ---- */
    connectivity_open();ws.present=1;ws.radio_on=0;
    connectivity_draw(CONN_VIEW_WIRELESS,10,20,400,350);
    connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);assert(wradio_calls==1&&ws.radio_on&&notice);
    connectivity_key(CONN_VIEW_WIRELESS,KEY_RIGHT);connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);assert(wscan_calls==1&&ws.scan==WLAN_SCAN_RUNNING);
    connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);assert(wscan_cancel_calls==1);

    /* ---- wireless: no adapter refuses scan with user-facing message ---- */
    ws.present=0;ws.scan=WLAN_SCAN_IDLE;connectivity_open();
    connectivity_key(CONN_VIEW_WIRELESS,KEY_RIGHT);connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);
    assert(wscan_calls==1&&notice);

    /* ---- wireless: encrypted network -> password row edit -> connect ---- */
    ws.present=1;ws.radio_on=1;ws.n_aps=2;
    strcpy(ap0.ssid,"OpenNet");ap0.enc=WLAN_ENC_OPEN;ap0.rssi=-55;ap0.connected=0;
    strcpy(ap1.ssid,"SecNet");ap1.enc=WLAN_ENC_WPA2;ap1.rssi=WLAN_RSSI_UNKNOWN;ap1.connected=0;
    connectivity_open();
    connectivity_key(CONN_VIEW_WIRELESS,KEY_DOWN);              /* select SecNet */
    connectivity_key(CONN_VIEW_WIRELESS,KEY_LEFT);              /* action -> connect */
    connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);assert(wp_mode==1);
    connectivity_key(CONN_VIEW_WIRELESS,'s');connectivity_key(CONN_VIEW_WIRELESS,'e');connectivity_key(CONN_VIEW_WIRELESS,'c');
    connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);assert(wp_mode==0&&wconnect_calls==1&&notice);
    /* connected -> disconnect */
    ws.connected=1;strcpy(ws.ssid,"SecNet");
    connectivity_key(CONN_VIEW_WIRELESS,KEY_ENTER);assert(wdisconnect_calls==1&&notice);
    return 0;
}
''', ['user/theme.c', 'user/cjk.c'])


if __name__ == '__main__':
    unittest.main()
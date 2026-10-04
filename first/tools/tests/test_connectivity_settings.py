"""Exercise real settings actions against controlled hardware status."""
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
static int enable_calls,dhcp_calls,on_calls,off_calls,scan_calls,cancel_calls,pair_calls,poll_calls;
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
int gfx_height(void){return 480;}
int main(void){
    theme_init(1,2);connectivity_open();connectivity_draw(0,10,20,400,350);
    connectivity_key(0,KEY_ENTER);assert(enable_calls==0&&notice);
    ns.nic_present=1;connectivity_key(0,KEY_ENTER);assert(enable_calls==1&&ns.enabled);
    connectivity_key(0,KEY_RIGHT);connectivity_key(0,KEY_ENTER);assert(dhcp_calls==0);
    ns.link_up=1;failure=-1;connectivity_key(0,KEY_ENTER);assert(dhcp_calls==1&&notice);
    // Clicking the actual switch follows the same production action path.
    connectivity_mouse(0,20,20+350-2*row_h()+2);assert(enable_calls==2&&!ns.enabled);
    connectivity_open();connectivity_draw(1,10,20,400,350);
    connectivity_key(1,KEY_ENTER);assert(on_calls==1&&bs.initializing&&!bs.powered);
    connectivity_key(1,KEY_RIGHT);connectivity_key(1,KEY_ENTER);assert(!scan_calls);
    bs.initializing=0;bs.present=bs.powered=1;
    connectivity_key(1,KEY_ENTER);assert(scan_calls==1&&bs.scanning);
    connectivity_key(1,KEY_ENTER);assert(cancel_calls==1&&!bs.scanning);
    connectivity_key(1,KEY_RIGHT);connectivity_key(1,KEY_ENTER);assert(!pair_calls);
    bs.host_bridge=1;bs.n_devices=1;strcpy(dev.name,"fixture device");
    connectivity_key(1,KEY_ENTER);assert(pair_calls==1&&bs.pairing);
    connectivity_key(1,KEY_RIGHT);connectivity_key(1,KEY_ENTER);assert(!off_calls);
    bs.pairing=0;dev.paired=1;connectivity_key(1,KEY_LEFT);connectivity_key(1,KEY_ENTER);assert(pair_calls==1);
    connectivity_key(1,KEY_DOWN);assert(selected==0);
    ticks=250;assert(connectivity_tick());ticks=500;assert(!connectivity_tick());
    bs.last_error=BT_ERR_TIMEOUT;ticks=750;assert(connectivity_tick()&&poll_calls==3);
    return 0;
}
''', ['user/theme.c', 'user/cjk.c'])


if __name__ == '__main__':
    unittest.main()

"""Exercise the actual C H4 driver through a bounded mock UART, not fake success."""
import shutil
import unittest

from test_gui_framework import run_c


UART = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#define IO_H
static uint8_t rx[65536], tx[65536], line_control;
static unsigned rx_read, rx_write, tx_count, io_count;
static uint32_t ticks;
static int uart_missing, tx_stalled;
uint32_t get_ticks(void) { return ticks; }
static uint8_t inb(uint16_t port) {
    assert(++io_count < 10000);
    if (uart_missing) return 255;
    if (port == 0x2FD) return (tx_stalled ? 0 : 0x20) | (rx_read < rx_write ? 1 : 0);
    if (port == 0x2F8) { assert(rx_read < rx_write); return rx[rx_read++]; }
    return 0;
}
static void outb(uint16_t port, uint8_t value) {
    assert(++io_count < 10000);
    if (port == 0x2FB) line_control = value;
    if (port == 0x2F8 && !(line_control & 0x80)) { assert(tx_count < sizeof(tx)); tx[tx_count++] = value; }
}
#include "bt.c"
static bt_status_t state(void) { bt_status_t s; bt_get_status(&s); return s; }
static void poll(void) { io_count = 0; bt_poll(); assert(io_count < 1100); }
static void bytes(const uint8_t* data, unsigned length) {
    assert(rx_write + length < sizeof(rx)); memcpy(rx + rx_write, data, length); rx_write += length;
}
static void event(uint8_t code, const uint8_t* data, unsigned length) {
    assert(length <= 255); uint8_t hdr[3] = {4, code, (uint8_t)length};
    bytes(hdr, 3); if (length) bytes(data, length); poll();
}
static void complete(uint16_t op, uint8_t status, const uint8_t* data, unsigned length) {
    uint8_t p[255] = {1, (uint8_t)op, (uint8_t)(op >> 8), status};
    if (length) memcpy(p + 4, data, length); event(14, p, length + 4);
}
static void accepted(uint16_t op, uint8_t status) {
    uint8_t p[4] = {status, 1, (uint8_t)op, (uint8_t)(op >> 8)}; event(15, p, 4);
}
static void sent(uint16_t op, const uint8_t* params, unsigned length) {
    poll(); assert(tx_count == length + 4); assert(tx[0] == 1);
    assert(tx[1] == (uint8_t)op && tx[2] == (uint8_t)(op >> 8) && tx[3] == length);
    if (length) assert(!memcmp(tx + 4, params, length)); tx_count = 0;
}
static void reset_uart(void) {
    rx_read = rx_write = tx_count = io_count = 0; uart_missing = tx_stalled = 0;
    line_control = 0; ticks = 100;
}
static void finish_boot(int host) {
    static const uint8_t addr[] = {6, 5, 4, 3, 2, 1};
    static const uint8_t caps[] = {'F', 'S', 'W', '1', 1};
    sent(0x0C03, 0, 0);
    assert(state().initializing && !state().present && !state().powered);
    complete(0x0C03, 0, 0, 0);
    assert(!state().powered); sent(0x1009, 0, 0);
    complete(0x1009, 0, addr, sizeof(addr)); sent(0xFC00, 0, 0);
    complete(0xFC00, host ? 0 : 1, host ? caps : 0, host ? sizeof(caps) : 0);
    assert(state().powered && state().present && state().real_hw && !state().initializing);
    assert(state().host_bridge == host && state().last_error == 0);
    assert(!strcmp(state().addr_str, "01:02:03:04:05:06"));
    poll(); assert(tx_count == 0 && !state().scanning && !bt_device_count());
}
static void boot(int host) { reset_uart(); assert(!bt_init()); finish_boot(host); }
static void scan(void) {
    const uint8_t params[5] = {0x33, 0x8B, 0x9E, 3, 0};
    assert(!bt_scan_request(3)); sent(0x0401, params, 5); accepted(0x0401, 0);
    assert(state().scanning);
}
static void done(void) { const uint8_t ok = 0; event(1, &ok, 1); assert(!state().scanning); }
static void extended(uint8_t* p, const char* name, unsigned flags) {
    memset(p, 0, 255); p[0] = 1;
    for (int i = 0; i < 6; ++i) p[1+i] = (uint8_t)(6-i);
    p[7] = 2; p[9] = 4; p[10] = 4; p[11] = 0x24; p[14] = 127;
    unsigned len = (unsigned)strlen(name); assert(len < 230);
    p[15] = (uint8_t)(len+1); p[16] = 9; memcpy(p+17, name, len);
    unsigned off = 17 + len; p[off] = 4; p[off+1] = 255;
    p[off+2] = 'F'; p[off+3] = 'S'; p[off+4] = (uint8_t)flags;
}
'''


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class TestBluetoothHci(unittest.TestCase):
    def check(self, body):
        run_c(UART + "\nint main(void) {\n" + body + "\nreturn 0;\n}\n", [], stub_gfx=False)

    def test_no_adapter_no_fallback_and_retry(self):
        self.check(r'''
reset_uart(); uart_missing=1; assert(bt_init()==-BT_ERR_NO_ADAPTER);
assert(!state().present && !state().powered && !state().real_hw && !bt_device_count());
uart_missing=0; assert(!bt_power_on()); poll();
assert(state().initializing && !state().present); assert(tx_count==4);
ticks+=2000; poll(); assert(state().last_error==BT_ERR_TIMEOUT);
assert(!state().powered && !state().initializing && !bt_device_count());
tx_count=0; assert(!bt_power_on()); finish_boot(0);
assert(bt_pair_request(0)==-BT_ERR_UNSUPPORTED);
''')

    def test_nonblocking_transmit_timeout_and_tick_wrap(self):
        self.check(r'''
reset_uart(); tx_stalled=1; ticks=0xFFFFFF00u; assert(!bt_init());
for(int i=0;i<20;++i) poll(); assert(!tx_count && !state().present);
ticks+=1999; poll(); assert(state().initializing);
ticks+=1; poll(); assert(state().last_error==BT_ERR_TIMEOUT && !state().powered);
tx_stalled=0; assert(!bt_power_on()); finish_boot(1);
uart_missing=1; poll(); assert(state().last_error==BT_ERR_TRANSPORT && !state().present);
''')

    def test_rejected_and_truncated_initialization_never_reports_ready(self):
        self.check(r'''
reset_uart(); assert(!bt_init()); sent(0x0C03,0,0); complete(0x0C03,3,0,0);
assert(!state().present && !state().powered && state().hci_status==3);
assert(state().last_error==BT_ERR_CONTROLLER);
assert(!bt_power_on()); sent(0x0C03,0,0);
uint8_t missing_status[3]={1,3,12}; event(14,missing_status,3);
assert(!state().present && !state().powered && state().last_error==BT_ERR_PROTOCOL);
assert(!bt_power_on()); finish_boot(0);
''')

    def test_real_inquiry_records_rssi_dedup_and_address_order(self):
        self.check(r'''
boot(0); scan();
uint8_t p[29]={2};
for(int i=0;i<6;++i){p[1+i]=(uint8_t)(6-i);p[15+i]=(uint8_t)(12-i);}
p[10]=4;p[11]=4;p[12]=0x24;p[24]=12;p[25]=1;p[26]=0x10;
event(2,p,sizeof(p)); assert(bt_device_count()==2);
bt_dev_t d; assert(!bt_device_get(0,&d)); assert(d.dev_class==0x240404 && d.rssi==127);
char addr[20];bt_addr_str(d.addr,addr);assert(!strcmp(addr,"01:02:03:04:05:06"));
uint8_t rssi[15]={1};memcpy(rssi+1,p+1,6);rssi[9]=4;rssi[10]=4;rssi[11]=0x24;rssi[14]=(uint8_t)-42;
event(0x22,rssi,sizeof(rssi));assert(bt_device_count()==2);bt_device_get(0,&d);assert(d.rssi==-42);
event(2,p,28);assert(state().last_error==BT_ERR_PROTOCOL && bt_device_count()==2);
done(); event(2,p,sizeof(p));assert(bt_device_count()==2);
assert(bt_device_get(-1,&d)<0 && bt_device_get(2,&d)<0 && bt_device_get(0,0)<0);
''')

    def test_extended_255_byte_event_utf8_and_host_metadata(self):
        self.check(r'''
boot(1); scan(); uint8_t p[255];
extended(p,"\xE8\x80\xB3\xE6\x9C\xBA Headset",3);
event(0x2F,p,255);assert(bt_device_count()==1);
bt_dev_t d;bt_device_get(0,&d);
assert(!strcmp(d.name,"\xE8\x80\xB3\xE6\x9C\xBA Headset"));
assert(d.paired && d.connected && d.rssi==127 && d.dev_class==0x240404);
extended(p,"Updated",0);event(0x2F,p,255);bt_device_get(0,&d);
assert(!strcmp(d.name,"Updated") && !d.paired && !d.connected && bt_device_count()==1);
done(); boot(0);scan();extended(p,"Device",3);event(0x2F,p,255);
bt_device_get(0,&d);assert(!d.paired && !d.connected);done();
''')

    def test_cancel_waits_for_controller_and_scan_timeout_stays_visible(self):
        self.check(r'''
boot(0);const uint8_t params[5]={0x33,0x8B,0x9E,3,0};
assert(!bt_scan_request(3));assert(!bt_scan_cancel());sent(0x0401,params,5);
accepted(0x0401,0);assert(state().cancelling && state().scanning);
sent(0x0402,0,0);complete(0x0402,0,0,0);
assert(!state().scanning && !state().cancelling && !state().last_error);
scan();ticks+=5840;poll();assert(state().cancelling && state().last_error==BT_ERR_TIMEOUT);
sent(0x0402,0,0);complete(0x0402,0,0,0);
assert(!state().scanning && state().last_error==BT_ERR_TIMEOUT);
assert(!bt_scan_request(3));sent(0x0401,params,5);accepted(0x0401,12);
assert(!state().scanning && state().last_error==BT_ERR_CONTROLLER && state().hci_status==12);
''')

    def test_pairing_acceptance_is_not_authentication_or_connection(self):
        self.check(r'''
boot(1);scan();uint8_t p[255];extended(p,"Headset",0);event(0x2F,p,255);
assert(bt_pair_request(0)==-BT_ERR_BUSY);done();
const uint8_t addr[6]={6,5,4,3,2,1};assert(!bt_pair_request(0));sent(0xFC01,addr,6);
accepted(0xFC01,0);bt_dev_t d;bt_device_get(0,&d);
assert(state().pairing && !d.paired && !d.connected);
assert(bt_scan_request(3)==-BT_ERR_BUSY);ticks+=119999;poll();assert(state().pairing);
complete(0xFC01,0,0,0);bt_device_get(0,&d);
assert(!state().pairing && d.paired && !d.connected && !state().last_error);
assert(bt_pair_request(0)==-BT_ERR_ARGUMENT);
scan();extended(p,"Headset",0);event(0x2F,p,255);done();
assert(!bt_pair_request(0));sent(0xFC01,addr,6);accepted(0xFC01,0);
const uint8_t error[4]={0xC7,4,0,0};complete(0xFC01,5,error,4);bt_device_get(0,&d);
assert(!d.paired && !d.connected && state().host_error==1223 && state().hci_status==5);
assert(state().powered && state().last_error==BT_ERR_CONTROLLER);
assert(!bt_pair_request(0));sent(0xFC01,addr,6);accepted(0xFC01,0);
ticks+=120000;poll();assert(!state().pairing && state().last_error==BT_ERR_TIMEOUT);
''')

    def test_h4_data_packets_partial_events_and_utf8_bounds(self):
        self.check(r'''
boot(1);scan();uint8_t p[255];extended(p,"Valid",0);
// Event-like bytes inside ACL/SCO/ISO packets must never be parsed as events.
const uint8_t fake[]={2,1,0,4,0,4,1,1,0,3,1,0,4,4,1,1,0,5,1,0,4,0,4,1,1,0};
bytes(fake,sizeof(fake));poll();assert(state().scanning && !bt_device_count());
const uint8_t hdr[]={4,0x2F,255};bytes(hdr,3);bytes(p,100);poll();assert(!bt_device_count());
bytes(p+100,155);poll();assert(bt_device_count()==1);
// A stalled partial event recovers after timeout, then accepts a new packet.
bytes(hdr,2);poll();ticks+=500;poll();assert(state().last_error==BT_ERR_PROTOCOL);
extended(p,"Renamed",0);event(0x2F,p,255);bt_dev_t d;bt_device_get(0,&d);assert(!strcmp(d.name,"Renamed"));
char longname[90];memset(longname,'A',62);memcpy(longname+62,"\xE8\x80\xB3",3);longname[65]=0;
extended(p,longname,0);event(0x2F,p,255);bt_device_get(0,&d);assert(strlen(d.name)==62);
p[15]=250;event(0x2F,p,255);assert(state().last_error==BT_ERR_PROTOCOL);
done();
''')

    def test_software_off_stops_scan_and_does_not_truncate_commands(self):
        self.check(r'''
boot(0);scan();bt_power_off();assert(!state().powered && !state().scanning && !bt_device_count());
sent(0x0C03,0,0);complete(0x0C03,0,0,0);assert(!state().powered && !state().initializing);
assert(bt_scan_request(3)==-BT_ERR_OFF);assert(!bt_power_on());finish_boot(0);
assert(bt_scan_request(-1)==-BT_ERR_ARGUMENT && bt_scan_request(62)==-BT_ERR_ARGUMENT);
const uint8_t params[5]={0x33,0x8B,0x9E,3,0};assert(!bt_scan_request(3));
bt_power_off();sent(0x0401,params,5);accepted(0x0401,0);sent(0x0C03,0,0);
complete(0x0C03,0,0,0);assert(!state().powered && !state().scanning && !state().pairing);
bt_get_status(0); assert(!strcmp(bt_error_string(BT_ERR_UNSUPPORTED),"Pairing requires Windows bridge"));
''')

    def test_optional_bridge_capability_timeout_keeps_real_controller(self):
        self.check(r'''
reset_uart();assert(!bt_init());sent(0x0C03,0,0);complete(0x0C03,0,0,0);
sent(0x1009,0,0);uint8_t addr[6]={6,5,4,3,2,1};complete(0x1009,0,addr,6);
sent(0xFC00,0,0);ticks+=2000;poll();
assert(state().powered && state().present && !state().host_bridge && !state().last_error);
scan();done();
''')


if __name__ == "__main__":
    unittest.main()

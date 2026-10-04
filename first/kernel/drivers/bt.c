// Polled HCI H4 management on COM2, 115200 8N1. A UART alone is not an adapter.
// Bluetooth Core, Vol 4, Parts A/E (H4 framing, HCI commands and event layouts):
// https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/host-controller-interface/uart-transport-layer.html
// https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/host-controller-interface/host-controller-interface-functional-specification.html
#include "bt.h"
#include "io.h"
#include "idt.h"
#define COM2 0x2F8
#define HCI_RESET 0x0C03
#define HCI_READ_BD_ADDR 0x1009
#define HCI_INQUIRY 0x0401
#define HCI_INQUIRY_CANCEL 0x0402
#define HCI_HOST_CAPS 0xFC00
#define HCI_HOST_PAIR 0xFC01
#define EV_INQUIRY_COMPLETE 0x01
#define EV_INQUIRY_RESULT 0x02
#define EV_CMD_COMPLETE 0x0E
#define EV_CMD_STATUS 0x0F
#define EV_HARDWARE_ERROR 0x10
#define EV_INQUIRY_RSSI 0x22
#define EV_INQUIRY_EXTENDED 0x2F
#define CMD_TIMEOUT_MS 2000u
#define PAIR_TIMEOUT_MS 120000u
#define RX_TIMEOUT_MS 500u
static bt_status_t g_status;
static bt_dev_t g_dev[BT_MAX_DEV];
static int g_uart, g_want_on, g_off_reset, g_cancel_requested, g_pair_index;
static int g_scan_timed_out;
static uint16_t g_pending;
static uint32_t g_deadline, g_scan_deadline, g_scan_duration;
static uint8_t g_tx[259];
static unsigned g_tx_count, g_tx_sent;
// Payload counts must hold 255 without wrapping. Unsupported ACL/SCO/ISO
// packets are skipped by their own lengths, not treated as HCI events.
static uint8_t g_rx_type, g_rx_header[4], g_rx_event[255];
static unsigned g_rx_header_count, g_rx_header_length, g_rx_count, g_rx_length;
static uint32_t g_rx_last;
static void zero_bytes(void* p, unsigned n) {
    uint8_t* b = (uint8_t*)p;
    for (unsigned i = 0; i < n; ++i) b[i] = 0;
}
static void copy_text(char* dst, const char* src, unsigned capacity) {
    unsigned n = 0;
    if (!capacity) return;
    while (n + 1 < capacity && src[n]) { dst[n] = src[n]; ++n; }
    dst[n] = 0;
}
static int expired(uint32_t now, uint32_t deadline) { return (int32_t)(now - deadline) >= 0; }
static void rx_reset(void) {
    g_rx_type = 0;
    g_rx_header_count = g_rx_header_length = g_rx_count = g_rx_length = 0;
}
static int reject(int error) {
    g_status.last_error = error;
    g_status.hci_status = 0;
    g_status.host_error = 0;
    return -error;
}
static void clear_error(void) {
    g_status.last_error = BT_ERR_NONE;
    g_status.hci_status = 0;
    g_status.host_error = 0;
}
static void fail_command(int error, uint8_t hci_status) {
    int was_initializing = g_status.initializing;
    g_pending = 0;
    g_tx_count = g_tx_sent = 0;
    g_status.initializing = g_status.scanning = g_status.cancelling = g_status.pairing = 0;
    g_cancel_requested = 0;
    g_status.last_error = error;
    g_status.hci_status = hci_status;
    if (was_initializing || error == BT_ERR_TIMEOUT || error == BT_ERR_TRANSPORT) {
        g_status.present = g_status.real_hw = g_status.powered = 0;
        g_status.host_bridge = 0;
        g_status.addr_str[0] = 0;
        g_uart = g_want_on = g_off_reset = 0;
        copy_text(g_status.hci, "No HCI adapter", sizeof(g_status.hci));
    }
}
void bt_addr_str(const uint8_t a[BT_ADDR_LEN], char* out) {
    static const char hex[] = "0123456789ABCDEF";
    unsigned n = 0;
    if (!a || !out) return;
    for (int i = 0; i < BT_ADDR_LEN; ++i) {
        if (i) out[n++] = ':';
        out[n++] = hex[a[i] >> 4]; out[n++] = hex[a[i] & 15];
    }
    out[n] = 0;
}
static void address_from_wire(uint8_t* dst, const uint8_t* wire) {
    for (int i = 0; i < BT_ADDR_LEN; ++i) dst[i] = wire[BT_ADDR_LEN - 1 - i];
}
static void queue_command(uint16_t opcode, const uint8_t* args, unsigned count) {
    g_pending = opcode;
    g_tx[0] = 1; g_tx[1] = (uint8_t)opcode; g_tx[2] = (uint8_t)(opcode >> 8);
    g_tx[3] = (uint8_t)count;
    for (unsigned i = 0; i < count; ++i) g_tx[4 + i] = args[i];
    g_tx_count = count + 4; g_tx_sent = 0;
    g_deadline = get_ticks() + (opcode == HCI_HOST_PAIR ? PAIR_TIMEOUT_MS : CMD_TIMEOUT_MS);
}
static void tx_poll(void) {
    // No spin wait; a stalled transmitter expires through the command timeout.
    for (unsigned budget = 0; budget < 16 && g_tx_sent < g_tx_count; ++budget) {
        uint8_t lsr = inb(COM2 + 5);
        if (lsr == 0xFF) { fail_command(BT_ERR_TRANSPORT, 0); return; }
        if (!(lsr & 0x20)) break;
        outb(COM2, g_tx[g_tx_sent++]);
    }
}
static bt_dev_t* add_device(const uint8_t* wire, uint32_t dev_class, int rssi) {
    uint8_t address[BT_ADDR_LEN];
    bt_dev_t* d = 0;
    address_from_wire(address, wire);
    for (int i = 0; i < g_status.n_devices; ++i) {
        int same = 1;
        for (int j = 0; j < BT_ADDR_LEN; ++j)
            if (g_dev[i].addr[j] != address[j]) { same = 0; break; }
        if (same) { d = &g_dev[i]; break; }
    }
    if (!d) {
        if (g_status.n_devices >= BT_MAX_DEV) return 0;
        d = &g_dev[g_status.n_devices++]; zero_bytes(d, sizeof(*d));
        for (int j = 0; j < BT_ADDR_LEN; ++j) d->addr[j] = address[j];
        copy_text(d->name, "BT ", sizeof(d->name)); bt_addr_str(address, d->name + 3);
        d->rssi = BT_RSSI_UNKNOWN;
    }
    d->dev_class = dev_class;
    if (rssi != BT_RSSI_UNKNOWN) d->rssi = rssi;
    return d;
}
// Keep valid UTF-8, strip control characters, never cut a multibyte character.
static void copy_name(bt_dev_t* device, const uint8_t* name, unsigned length) {
    char text[sizeof(device->name)];
    unsigned input = 0, output = 0;
    while (input < length && name[input]) {
        uint8_t c = name[input]; unsigned count = 1;
        if (c < 0x20 || c == 0x7F) { ++input; continue; }
        if (c >= 0xC2 && c <= 0xDF) count = 2;
        else if (c >= 0xE0 && c <= 0xEF) count = 3;
        else if (c >= 0xF0 && c <= 0xF4) count = 4;
        else if (c >= 0x80) { ++input; continue; }
        if (input + count > length || output + count >= sizeof(text)) break;
        int valid = 1;
        for (unsigned i = 1; i < count; ++i) if ((name[input + i] & 0xC0) != 0x80) valid = 0;
        if (count == 3 && ((c == 0xE0 && name[input + 1] < 0xA0) ||
                          (c == 0xED && name[input + 1] >= 0xA0))) valid = 0;
        if (count == 4 && ((c == 0xF0 && name[input + 1] < 0x90) ||
                          (c == 0xF4 && name[input + 1] >= 0x90))) valid = 0;
        if (!valid) { ++input; continue; }
        for (unsigned i = 0; i < count; ++i) text[output++] = (char)name[input++];
    }
    if (output) { text[output] = 0; copy_text(device->name, text, sizeof(device->name)); }
}
static void read_eir(bt_dev_t* device, const uint8_t* eir, unsigned length) {
    unsigned offset = 0; int complete_name = 0;
    while (offset < length) {
        unsigned size = eir[offset];
        if (!size) break;
        if (size > length - offset - 1) { g_status.last_error = BT_ERR_PROTOCOL; return; }
        uint8_t type = eir[offset + 1];
        if (type == 9 || (type == 8 && !complete_name)) {
            copy_name(device, eir + offset + 2, size - 1);
            if (type == 9) complete_name = 1;
        } else if (type == 0xFF && g_status.host_bridge && size >= 4 &&
                   eir[offset + 2] == 'F' && eir[offset + 3] == 'S') {
            device->paired = !!(eir[offset + 4] & 1);
            device->connected = !!(eir[offset + 4] & 2);
        }
        offset += size + 1;
    }
}
static void read_inquiry(uint8_t code, const uint8_t* p, unsigned length) {
    if (!g_status.scanning || !g_want_on || !length) return;
    unsigned count = p[0], stride = code == EV_INQUIRY_EXTENDED ? 254 : 14;
    if (!count || (code == EV_INQUIRY_EXTENDED && count != 1) || length != 1 + count * stride) {
        g_status.last_error = BT_ERR_PROTOCOL; return;
    }
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t* q = p + 1 + i * stride;
        unsigned cls_offset = code == EV_INQUIRY_RESULT ? 9 : 8;
        uint32_t cls = q[cls_offset] | ((uint32_t)q[cls_offset + 1] << 8) |
                       ((uint32_t)q[cls_offset + 2] << 16);
        int rssi = code == EV_INQUIRY_RESULT ? BT_RSSI_UNKNOWN : (int)(int8_t)q[13];
        bt_dev_t* device = add_device(q, cls, rssi);
        if (device && code == EV_INQUIRY_EXTENDED) read_eir(device, q + 14, 240);
    }
}
static void finish_initialization(void) {
    g_status.initializing = 0; g_status.powered = g_want_on; clear_error();
}
static void on_event(uint8_t code, const uint8_t* p, unsigned length) {
    if (code == EV_CMD_COMPLETE) {
        if (length < 3) { g_status.last_error = BT_ERR_PROTOCOL; return; }
        uint16_t opcode = (uint16_t)(p[1] | ((uint16_t)p[2] << 8));
        if (!g_pending || opcode != g_pending || g_tx_sent != g_tx_count) return;
        if (length < 4) { fail_command(BT_ERR_PROTOCOL, 0); return; }
        g_pending = 0; g_tx_count = g_tx_sent = 0;
        if (opcode == HCI_HOST_CAPS) {
            // Unsupported vendor commands are expected on ordinary HCI modules.
            if (!p[3] && length >= 9 && p[4] == 'F' && p[5] == 'S' &&
                p[6] == 'W' && p[7] == '1' && (p[8] & 1)) {
                g_status.host_bridge = 1;
                copy_text(g_status.hci, "Windows HCI bridge", sizeof(g_status.hci));
            }
            finish_initialization(); return;
        }
        if (p[3]) {
            if (opcode == HCI_HOST_PAIR && length >= 8)
                g_status.host_error = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
                    ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
            fail_command(BT_ERR_CONTROLLER, p[3]); return;
        }
        if (opcode == HCI_RESET) {
            g_status.present = g_status.real_hw = 1;
            if (g_want_on) queue_command(HCI_READ_BD_ADDR, 0, 0);
            else g_off_reset = 0;
        } else if (opcode == HCI_READ_BD_ADDR) {
            if (length != 10) { fail_command(BT_ERR_PROTOCOL, 0); return; }
            uint8_t address[BT_ADDR_LEN]; address_from_wire(address, p + 4);
            bt_addr_str(address, g_status.addr_str);
            if (g_want_on) queue_command(HCI_HOST_CAPS, 0, 0);
        } else if (opcode == HCI_INQUIRY_CANCEL) {
            g_status.scanning = g_status.cancelling = g_cancel_requested = 0;
            if (!g_scan_timed_out) clear_error();
        } else if (opcode == HCI_HOST_PAIR) {
            if (g_want_on && g_pair_index >= 0 && g_pair_index < g_status.n_devices)
                g_dev[g_pair_index].paired = 1;
            g_status.pairing = 0; clear_error();
        }
    } else if (code == EV_CMD_STATUS) {
        if (length != 4) { g_status.last_error = BT_ERR_PROTOCOL; return; }
        uint16_t opcode = (uint16_t)(p[2] | ((uint16_t)p[3] << 8));
        if (!g_pending || opcode != g_pending || g_tx_sent != g_tx_count) return;
        if (opcode == HCI_HOST_CAPS) {
            if (p[0]) { g_pending = 0; g_tx_count = g_tx_sent = 0; finish_initialization(); }
            return;
        }
        if (p[0]) { fail_command(BT_ERR_CONTROLLER, p[0]); return; }
        if (opcode == HCI_INQUIRY) {
            g_pending = 0; g_tx_count = g_tx_sent = 0;
            g_scan_deadline = get_ticks() + g_scan_duration + CMD_TIMEOUT_MS;
        }
        // Pairing acceptance is not completion; wait for the bridge's result.
    } else if (code == EV_INQUIRY_COMPLETE) {
        if (!g_status.scanning) return;
        if (length != 1) { g_status.last_error = BT_ERR_PROTOCOL; return; }
        g_status.scanning = 0;
        if (p[0]) { g_status.last_error = BT_ERR_CONTROLLER; g_status.hci_status = p[0]; }
        if (!g_pending) { g_status.cancelling = g_cancel_requested = 0; }
    } else if (code == EV_INQUIRY_RESULT || code == EV_INQUIRY_RSSI || code == EV_INQUIRY_EXTENDED) {
        read_inquiry(code, p, length);
    } else if (code == EV_HARDWARE_ERROR) fail_command(BT_ERR_TRANSPORT, length ? p[0] : 0);
}
static void rx_byte(uint8_t value) {
    g_rx_last = get_ticks();
    if (!g_rx_type) {
        if (value != 2 && value != 3 && value != 4 && value != 5) return;
        g_rx_type = value; g_rx_header_count = g_rx_count = g_rx_length = 0;
        g_rx_header_length = value == 4 ? 2 : value == 3 ? 3 : 4; return;
    }
    if (g_rx_header_count < g_rx_header_length) {
        g_rx_header[g_rx_header_count++] = value;
        if (g_rx_header_count != g_rx_header_length) return;
        if (g_rx_type == 4) g_rx_length = g_rx_header[1];
        else if (g_rx_type == 3) g_rx_length = g_rx_header[2];
        else g_rx_length = g_rx_header[2] | ((unsigned)g_rx_header[3] << 8);
        if (g_rx_type == 5) g_rx_length &= 0x3FFF;
        if (!g_rx_length) {
            uint8_t type = g_rx_type, code = g_rx_header[0]; rx_reset();
            if (type == 4) on_event(code, g_rx_event, 0);
        }
        return;
    }
    if (g_rx_type == 4) g_rx_event[g_rx_count] = value;
    if (++g_rx_count >= g_rx_length) {
        uint8_t type = g_rx_type, code = g_rx_header[0]; unsigned length = g_rx_length;
        rx_reset(); if (type == 4) on_event(code, g_rx_event, length);
    }
}
int bt_power_on(void) {
    if (g_pending || g_status.scanning || g_status.pairing) return reject(BT_ERR_BUSY);
    if (g_status.powered) { clear_error(); return 0; }
    zero_bytes(&g_status, sizeof(g_status)); zero_bytes(g_dev, sizeof(g_dev));
    g_uart = g_want_on = g_off_reset = g_cancel_requested = g_scan_timed_out = 0;
    g_tx_count = g_tx_sent = 0; g_pair_index = -1; rx_reset();
    copy_text(g_status.hci, "No HCI adapter", sizeof(g_status.hci));
    if (inb(COM2 + 5) == 0xFF) return reject(BT_ERR_NO_ADAPTER);
    outb(COM2 + 1, 0x00); outb(COM2 + 3, 0x80);
    outb(COM2, 0x01); outb(COM2 + 1, 0x00); outb(COM2 + 3, 0x03);
    outb(COM2 + 2, 0xC7); outb(COM2 + 4, 0x0B);
    // Bounded drain prevents a stale partial response being accepted as fresh.
    for (unsigned i = 0; i < 512; ++i) {
        uint8_t lsr = inb(COM2 + 5);
        if (lsr == 0xFF || !(lsr & 1)) break;
        (void)inb(COM2);
    }
    g_uart = g_want_on = g_status.initializing = 1;
    copy_text(g_status.hci, "HCI UART (COM2)", sizeof(g_status.hci));
    queue_command(HCI_RESET, 0, 0); return 0;
}
int bt_init(void) {
    g_pending = 0; zero_bytes(&g_status, sizeof(g_status)); return bt_power_on();
}
void bt_power_off(void) {
    g_want_on = 0;
    g_status.powered = g_status.initializing = g_status.scanning = 0;
    g_status.cancelling = g_status.pairing = g_status.n_devices = 0;
    g_cancel_requested = 0;
    // Do not truncate an in-flight H4 packet; Reset follows its response.
    // HCI Reset stops inquiry but does not guarantee physical radio power off.
    g_off_reset = g_uart;
    if (g_off_reset && !g_pending) { g_off_reset = 0; queue_command(HCI_RESET, 0, 0); }
}
int bt_scan_request(int seconds) {
    if (!g_status.powered) return reject(g_status.initializing ? BT_ERR_BUSY : BT_ERR_OFF);
    if (g_pending || g_status.scanning || g_status.cancelling || g_status.pairing) return reject(BT_ERR_BUSY);
    if (seconds < 0 || seconds > 61) return reject(BT_ERR_ARGUMENT);
    if (!seconds) seconds = 8;
    unsigned units = ((unsigned)seconds * 1000 + 1279) / 1280;
    uint8_t parameters[5] = {0x33, 0x8B, 0x9E, (uint8_t)units, 0};
    g_scan_duration = units * 1280; g_scan_deadline = get_ticks() + g_scan_duration + CMD_TIMEOUT_MS;
    g_status.n_devices = 0; g_status.scanning = 1;
    g_status.cancelling = g_cancel_requested = g_scan_timed_out = 0;
    clear_error(); queue_command(HCI_INQUIRY, parameters, sizeof(parameters)); return 0;
}
void bt_scan_start(int seconds) { (void)bt_scan_request(seconds); }
int bt_scan_cancel(void) {
    if (!g_status.scanning) return reject(BT_ERR_OFF);
    if (g_status.cancelling) return 0;
    g_status.cancelling = g_cancel_requested = 1; clear_error();
    if (!g_pending) queue_command(HCI_INQUIRY_CANCEL, 0, 0);
    return 0;
}
int bt_pair_request(int index) {
    if (!g_status.powered) return reject(g_status.initializing ? BT_ERR_BUSY : BT_ERR_OFF);
    if (!g_status.host_bridge) return reject(BT_ERR_UNSUPPORTED);
    if (g_pending || g_status.scanning || g_status.cancelling || g_status.pairing) return reject(BT_ERR_BUSY);
    if (index < 0 || index >= g_status.n_devices || g_dev[index].paired) return reject(BT_ERR_ARGUMENT);
    uint8_t address[BT_ADDR_LEN];
    for (int i = 0; i < BT_ADDR_LEN; ++i) address[i] = g_dev[index].addr[BT_ADDR_LEN - 1 - i];
    g_pair_index = index; g_status.pairing = 1;
    clear_error(); queue_command(HCI_HOST_PAIR, address, sizeof(address)); return 0;
}
void bt_poll(void) {
    if (!g_uart) return;
    uint32_t now = get_ticks();
    if (g_rx_type && expired(now, g_rx_last + RX_TIMEOUT_MS)) { rx_reset(); g_status.last_error = BT_ERR_PROTOCOL; }
    tx_poll(); if (!g_uart) return;
    for (unsigned budget = 0; budget < 512; ++budget) {
        uint8_t lsr = inb(COM2 + 5);
        if (lsr == 0xFF) { fail_command(BT_ERR_TRANSPORT, 0); break; }
        if (lsr & 0x1E) {
            rx_reset(); g_status.last_error = BT_ERR_PROTOCOL;
            if (lsr & 1) (void)inb(COM2);
            break;
        }
        if (!(lsr & 1)) break;
        rx_byte(inb(COM2)); if (!g_uart) break;
    }
    if (!g_uart) return;
    if (g_pending && expired(now, g_deadline)) {
        if (g_pending == HCI_HOST_CAPS && g_tx_sent == g_tx_count) {
            // Silence from this optional vendor query must not disable ordinary HCI.
            g_pending = 0; g_tx_count = g_tx_sent = 0; finish_initialization();
        } else fail_command(BT_ERR_TIMEOUT, 0);
    }
    if (!g_uart) return;
    if (g_off_reset && !g_pending) { g_off_reset = 0; queue_command(HCI_RESET, 0, 0); }
    else if (g_cancel_requested && g_status.scanning && !g_pending) queue_command(HCI_INQUIRY_CANCEL, 0, 0);
    else if (g_status.scanning && !g_pending && expired(now, g_scan_deadline)) {
        // Missing Inquiry Complete is a timeout, not a successful scan.
        g_status.cancelling = g_cancel_requested = g_scan_timed_out = 1;
        g_status.last_error = BT_ERR_TIMEOUT; queue_command(HCI_INQUIRY_CANCEL, 0, 0);
    }
}
void bt_get_status(bt_status_t* status) { if (status) *status = g_status; }
int bt_scanning(void) { return g_status.scanning; }
int bt_device_count(void) { return g_status.n_devices; }
int bt_device_get(int index, bt_dev_t* out) {
    if (!out || index < 0 || index >= g_status.n_devices) return -BT_ERR_ARGUMENT;
    *out = g_dev[index]; return 0;
}
const char* bt_error_string(int error) {
    switch (error) {
        case BT_ERR_NONE: return "OK";
        case BT_ERR_NO_ADAPTER: return "No HCI adapter";
        case BT_ERR_TIMEOUT: return "Controller timed out";
        case BT_ERR_BUSY: return "Bluetooth is busy";
        case BT_ERR_OFF: return "Bluetooth is off";
        case BT_ERR_CONTROLLER: return "Controller rejected request";
        case BT_ERR_PROTOCOL: return "Malformed HCI packet";
        case BT_ERR_TRANSPORT: return "HCI transport unavailable";
        case BT_ERR_UNSUPPORTED: return "Pairing requires Windows bridge";
        case BT_ERR_ARGUMENT: return "Invalid Bluetooth request";
        default: return "Bluetooth error";
    }
}

// COM2 HCI H4 management; no automatic simulated controller.
// USB/PCI Bluetooth, BLE, HID and audio profiles are not implemented here.
#ifndef BT_H
#define BT_H
#include <stdint.h>
#define BT_ADDR_LEN 6
#define BT_MAX_DEV 16
#define BT_RSSI_UNKNOWN 127
enum {
    BT_ERR_NONE = 0, BT_ERR_NO_ADAPTER = 1, BT_ERR_TIMEOUT = 2,
    BT_ERR_BUSY = 3, BT_ERR_OFF = 4, BT_ERR_CONTROLLER = 5,
    BT_ERR_PROTOCOL = 6, BT_ERR_TRANSPORT = 7,
    BT_ERR_UNSUPPORTED = 8, BT_ERR_ARGUMENT = 9
};
typedef struct {
    uint8_t addr[BT_ADDR_LEN]; // Display big-endian order, unlike HCI wire order.
    uint32_t dev_class;
    int rssi;                 // BT_RSSI_UNKNOWN if no measured value exists.
    char name[64];            // UTF-8 EIR name, or an address label.
    int paired;              // Authenticated according to the Windows bridge.
    int connected;           // Not inferred from discovery or successful pairing.
} bt_dev_t;
typedef struct {
    int present, real_hw, powered, scanning, n_devices;
    char addr_str[20];
    char hci[24];
    int initializing, cancelling, host_bridge, pairing;
    int last_error;           // Positive BT_ERR_* code.
    uint8_t hci_status;
    uint32_t host_error;      // Optional bridge Win32 error.
} bt_status_t;
// Nonblocking: 0 means accepted, not completed. Failure = negative BT_ERR_*.
// One owning GUI/event loop must call bt_poll(); there is no competing thread.
int bt_init(void);
int bt_power_on(void);        // Also retries missing/unresponsive hardware.
void bt_power_off(void);      // Software disable + Reset; not physical radio power.
void bt_poll(void);
void bt_get_status(bt_status_t* st);
const char* bt_error_string(int error);
int bt_scan_request(int seconds); // Classic inquiry, 1..61 seconds (0 = 8).
int bt_scan_cancel(void);
void bt_scan_start(int seconds);  // Compatibility wrapper.
int bt_pair_request(int device_index); // Explicit user action, FSW1 bridge only.
int bt_scanning(void);
int bt_device_count(void);
int bt_device_get(int i, bt_dev_t* out);
void bt_addr_str(const uint8_t a[BT_ADDR_LEN], char* out); // out >= 18 bytes.
#endif

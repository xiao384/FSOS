// net_wifi.c - 无线网络连接管理 (设备抽象层 + 状态机)
//
// 复用 net.c 的 DHCP/DNS/TCP: 连接成功后置网卡 link_up, 由 net_poll 检测链路变化
// 并触发与有线完全相同的异步 DHCP 流程 (link_type 随之切换为无线)。
//
// 安全: 密码仅内存持有, 不写串口日志、不持久化 (spec 4.3-5)。
#include "net_wifi.h"
#include "net.h"
#include "serial.h"
#include "idt.h"          // get_ticks

// ---------------- 内部状态 ----------------
static netdev_t*         g_wifi_dev;          // 已注册的无线网卡 (可为 0)
static int               g_present;           // 1 = 检测到受支持硬件
static int               g_radio_on;          // 射频开关
static wlan_scan_state_t g_scan;              // 扫描状态机
static uint32_t          g_scan_deadline;     // 扫描结束时刻 (ticks)
static int               g_connecting;        // 连接协商中
static uint32_t          g_connect_deadline;
static int               g_connected;         // 已连接
static char              g_ssid[WLAN_SSID_MAX];
static int               g_rssi;
static int               g_last_error;
static wlan_ap_t         g_aps[WL_MAX_AP];
static int               g_n_aps;

static void w_cpy(char* d, const char* s, int cap) {
    int i = 0;
    if (s) for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = 0;
}
static int w_eq(const char* a, const char* b) {
    if (!a || !b) return 0;
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}
static void w_klog(const char* s) { while (*s) serial_debug_putc(*s++); }

// ---------------- 探测 / 射频 ----------------
int wlan_init(void) {
    g_wifi_dev = netdev_get_wifi();
    g_present  = (g_wifi_dev && g_wifi_dev->present) ? 1 : 0;
    if (!g_present) {
        g_radio_on=0; g_scan=WLAN_SCAN_IDLE; g_connecting=g_connected=0;
        g_ssid[0]=0; g_n_aps=0; g_rssi=WLAN_RSSI_UNKNOWN;
    }
    w_klog(g_present ? "wifi: adapter detected\r\n" : "wifi: no supported adapter\r\n");
    return 0;   // 无硬件不是错误; 幂等, 不清除已建立的连接状态
}

void wlan_radio_set(int on) {
    on = on ? 1 : 0;
    if (on == g_radio_on) return;
    if (on && !g_present) { g_last_error=WLAN_ERR_NO_ADAPTER; return; }
    g_radio_on = on;
    if (!on) {
        if (g_scan!=WLAN_SCAN_IDLE && g_wifi_dev && g_wifi_dev->wifi_scan_cancel) g_wifi_dev->wifi_scan_cancel();
        if ((g_connected || g_connecting) && g_wifi_dev && g_wifi_dev->wifi_disconnect) g_wifi_dev->wifi_disconnect();
        g_scan = WLAN_SCAN_IDLE;
        g_connecting = g_connected = 0;
        g_ssid[0] = 0; g_rssi = WLAN_RSSI_UNKNOWN;
        if (g_wifi_dev) g_wifi_dev->link_up = 0;
    }
    w_klog(on ? "wifi: radio on\r\n" : "wifi: radio off\r\n");
}

void wlan_get_status(wlan_status_t* out) {
    if (!out) return;
    out->present    = g_present;
    out->radio_on   = g_radio_on;
    out->scan       = g_scan;
    out->connecting = g_connecting;
    out->connected  = g_connected;
    w_cpy(out->ssid, g_ssid, sizeof(out->ssid));
    out->rssi       = g_rssi;
    out->n_aps      = g_n_aps;
    out->last_error = g_last_error;
}

const char* wlan_error_string(int err) {
    switch (err) {
        case WLAN_ERR_NONE:       return "无线操作已完成";
        case WLAN_ERR_NO_ADAPTER: return "未检测到支持的无线网卡";
        case WLAN_ERR_OFF:        return "无线网络已关闭，请先开启";
        case WLAN_ERR_BUSY:       return "请等待当前无线操作完成";
        case WLAN_ERR_AUTH:       return "无线密码错误，请重试";
        case WLAN_ERR_TIMEOUT:    return "无线扫描未完成，可重试";
        case WLAN_ERR_ARGUMENT:   return "请先扫描并选择一个无线网络";
        case WLAN_ERR_DRIVER:     return "无线驱动暂不支持此操作";
        default:                  return "无线操作未完成，请稍后重试";
    }
}

// ---------------- 扫描状态机 ----------------
int wlan_scan_request(int seconds) {
    if (!g_present)  { g_last_error = WLAN_ERR_NO_ADAPTER; return -WLAN_ERR_NO_ADAPTER; }
    if (!g_radio_on) { g_last_error = WLAN_ERR_OFF;        return -WLAN_ERR_OFF; }
    if (g_connecting || g_scan != WLAN_SCAN_IDLE) { g_last_error = WLAN_ERR_BUSY; return -WLAN_ERR_BUSY; }
    if (seconds == 0) seconds = WLAN_DEFAULT_SCAN_SEC;
    if (seconds < WLAN_MIN_SCAN_SEC || seconds > WLAN_MAX_SCAN_SEC) {
        g_last_error = WLAN_ERR_ARGUMENT; return -WLAN_ERR_ARGUMENT;
    }
    if (!g_wifi_dev || !g_wifi_dev->wifi_scan) { g_last_error=WLAN_ERR_DRIVER; return -WLAN_ERR_DRIVER; }
    g_n_aps = 0;
    g_scan = WLAN_SCAN_RUNNING;
    g_scan_deadline = get_ticks() + (uint32_t)seconds * 1000u;
    g_last_error = WLAN_ERR_NONE;
    if (g_wifi_dev->wifi_scan(seconds)!=0) {
        g_scan=WLAN_SCAN_IDLE; g_last_error=WLAN_ERR_DRIVER; return -WLAN_ERR_DRIVER;
    }
    w_klog("wifi: scan start\r\n");
    return 0;
}

int wlan_scan_cancel(void) {
    if (g_scan != WLAN_SCAN_RUNNING) { g_last_error = WLAN_ERR_ARGUMENT; return -WLAN_ERR_ARGUMENT; }
    if (!g_wifi_dev || !g_wifi_dev->wifi_scan_cancel || g_wifi_dev->wifi_scan_cancel()!=0) {
        g_last_error=WLAN_ERR_DRIVER; return -WLAN_ERR_DRIVER;
    }
    g_scan = WLAN_SCAN_STOPPING;
    return 0;
}

int wlan_scan_count(void) { return g_n_aps; }

int wlan_scan_get(int index, wlan_ap_t* out) {
    if (!out || index < 0 || index >= g_n_aps) return -1;
    *out = g_aps[index];
    return 0;
}

void wlan_poll(void) {
    if (g_connecting && (int32_t)(get_ticks()-g_connect_deadline)>=0) {
        g_connecting=0; g_connected=0; g_last_error=WLAN_ERR_TIMEOUT;
        if (g_wifi_dev) { g_wifi_dev->link_up=0; if (g_wifi_dev->wifi_disconnect) g_wifi_dev->wifi_disconnect(); }
    }
    if (g_scan == WLAN_SCAN_RUNNING) {
        if ((int32_t)(get_ticks() - g_scan_deadline) >= 0) {
            g_scan = WLAN_SCAN_IDLE;
            w_klog("wifi: scan done\r\n");
        }
    } else if (g_scan == WLAN_SCAN_STOPPING) {
        g_scan = WLAN_SCAN_IDLE;
        w_klog("wifi: scan stopped\r\n");
    }
}

void wlan_report_ap(const char* ssid, int hidden, int rssi, int enc) {
    if (g_scan != WLAN_SCAN_RUNNING) return;
    if (g_n_aps >= WL_MAX_AP) return;
    wlan_ap_t* a = &g_aps[g_n_aps++];
    w_cpy(a->ssid, ssid, sizeof(a->ssid));
    a->hidden = hidden ? 1 : 0;
    a->rssi = rssi;
    a->enc = (wlan_enc_t)enc;
    a->connected = 0;
}

// ---------------- 连接 / 断开 ----------------
int wlan_connect(const char* ssid, const char* password) {
    if (!g_present)  { g_last_error = WLAN_ERR_NO_ADAPTER; return -WLAN_ERR_NO_ADAPTER; }
    if (!g_radio_on) { g_last_error = WLAN_ERR_OFF;        return -WLAN_ERR_OFF; }
    if (g_connecting || g_scan != WLAN_SCAN_IDLE) { g_last_error = WLAN_ERR_BUSY; return -WLAN_ERR_BUSY; }
    if (!ssid || !ssid[0]) { g_last_error = WLAN_ERR_ARGUMENT; return -WLAN_ERR_ARGUMENT; }
    if (!g_wifi_dev || !g_wifi_dev->wifi_connect) { g_last_error=WLAN_ERR_DRIVER; return -WLAN_ERR_DRIVER; }

    wlan_enc_t enc = WLAN_ENC_OPEN;
    int known = 0;
    for (int i = 0; i < g_n_aps; i++) if (w_eq(g_aps[i].ssid, ssid)) { enc = g_aps[i].enc; known = 1; break; }
    if (known && enc != WLAN_ENC_OPEN && (!password || !password[0])) {
        g_last_error = WLAN_ERR_AUTH; return -WLAN_ERR_AUTH;   // 加密网络须非空密码, 不触发 DHCP
    }

    g_connecting = 1;
    g_connect_deadline=get_ticks()+30000u;
    g_last_error = WLAN_ERR_NONE;
    if (g_wifi_dev && g_wifi_dev->wifi_connect) {
        int r = g_wifi_dev->wifi_connect(ssid, password);
        if (r != 0) { g_connecting = 0; g_last_error = WLAN_ERR_AUTH; return -WLAN_ERR_AUTH; }
    }
    return 0;   // 只有真实驱动接受请求才等待 wlan_report_connected 回填
}

int wlan_disconnect(void) {
    if (!g_connected && !g_connecting) { g_last_error = WLAN_ERR_ARGUMENT; return -WLAN_ERR_ARGUMENT; }
    g_connected = 0; g_connecting = 0;
    g_ssid[0] = 0; g_rssi = WLAN_RSSI_UNKNOWN;
    if (g_wifi_dev) g_wifi_dev->link_up = 0;
    if (g_wifi_dev && g_wifi_dev->wifi_disconnect) g_wifi_dev->wifi_disconnect();
    for (int i = 0; i < g_n_aps; i++) g_aps[i].connected = 0;
    g_last_error = WLAN_ERR_NONE;
    w_klog("wifi: disconnected\r\n");
    return 0;
}

void wlan_report_connected(int ok, const char* ssid, int rssi) {
    if (!g_present || !g_radio_on || !g_connecting) return; // 取消/关闭后的迟到响应不能重新连接
    g_connecting = 0;
    if (!ok) {
        g_connected = 0;
        if (g_wifi_dev) g_wifi_dev->link_up=0;
        g_last_error = WLAN_ERR_AUTH;     // 认证失败: 不置 connected, 不触发 DHCP
        return;
    }
    g_connected = 1;
    w_cpy(g_ssid, ssid, sizeof(g_ssid));
    g_rssi = rssi;
    for (int i = 0; i < g_n_aps; i++) g_aps[i].connected = w_eq(g_aps[i].ssid, ssid) ? 1 : 0;
    if (g_wifi_dev) g_wifi_dev->link_up = 1;   // 通知 net.c: 链路 up -> net_poll 触发共用 DHCP
    g_last_error = WLAN_ERR_NONE;
    w_klog("wifi: connected\r\n");
}

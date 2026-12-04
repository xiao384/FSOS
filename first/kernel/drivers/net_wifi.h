// net_wifi.h - 无线网络适配器抽象与连接管理接口
//
// 定位: 无线连接管理 (STA 模式) 的设备抽象层与状态机, 复用 net.c 的 DHCP/DNS/TCP,
// 不另起协议栈。真实无线驱动实现 netdev_t 的 wifi_* 回调并注册; 无受支持硬件时
// present=0 是一等公民 (面板据此显示"未检测到支持的无线网卡"), wlan_init 返回 0。
//
// 本层不做射频/基带寄存器编程、固件加载与中断处理 (由驱动承担);
// 不支持 802.1X/EAP、Wi-Fi Direct、AP 热点。
#ifndef NET_WIFI_H
#define NET_WIFI_H

#include <stdint.h>
#include "net.h"          // link_type_t / netdev_t

#define WLAN_SSID_MAX     33      // 含结尾 '\0' (SSID 最长 32)
#define WL_MAX_AP         16      // 可用网络表容量上限 (spec 6.2-9)
#define WLAN_RSSI_UNKNOWN (-128)  // 未知信号强度, 不得以 0 冒充 (spec 6.2-5)
#define WLAN_DEFAULT_SCAN_SEC  8  // 默认扫描时长 (spec 4.1-9)
#define WLAN_MAX_SCAN_SEC     61  // 扫描时长上限
#define WLAN_MIN_SCAN_SEC      1  // 扫描时长下限

typedef enum {
    WLAN_SCAN_IDLE     = 0,   // 空闲
    WLAN_SCAN_RUNNING  = 1,   // 扫描中
    WLAN_SCAN_STOPPING = 2    // 正在停止
} wlan_scan_state_t;

typedef enum {
    WLAN_ENC_OPEN = 0,        // 开放网络
    WLAN_ENC_WEP  = 1,
    WLAN_ENC_WPA  = 2,
    WLAN_ENC_WPA2 = 3,
    WLAN_ENC_UNKNOWN = 4
} wlan_enc_t;

typedef enum {
    WLAN_ERR_NONE       = 0,
    WLAN_ERR_NO_ADAPTER = 1,  // 未检测到受支持的无线网卡
    WLAN_ERR_OFF        = 2,  // 射频已关闭
    WLAN_ERR_BUSY       = 3,  // 当前有无线操作进行中 (扫描/连接)
    WLAN_ERR_AUTH       = 4,  // 密码错误 / 认证失败
    WLAN_ERR_TIMEOUT    = 5,  // 超时
    WLAN_ERR_ARGUMENT   = 6,  // 参数非法
    WLAN_ERR_DRIVER     = 7   // 驱动未提供能力或拒绝请求
} wlan_err_t;

// 可用网络条目 (spec 6.2)
typedef struct {
    char        ssid[WLAN_SSID_MAX];
    int         hidden;       // 1 = 隐藏 SSID (以占位标识展示)
    int         rssi;         // dBm; WLAN_RSSI_UNKNOWN 表示未知
    wlan_enc_t  enc;
    int         connected;    // 1 = 当前已连接该网络
} wlan_ap_t;

// 无线状态快照 (spec 6.2)
typedef struct {
    int               present;     // 1 = 检测到受支持无线网卡
    int               radio_on;    // 射频开关
    wlan_scan_state_t scan;        // 扫描状态
    int               connecting;  // 正在连接协商
    int               connected;   // 已连接
    char              ssid[WLAN_SSID_MAX];  // 当前连接 SSID
    int               rssi;        // 当前信号强度
    int               n_aps;       // 可用网络数量 (<= WL_MAX_AP)
    int               last_error;  // 最近一次错误码 (wlan_err_t)
} wlan_status_t;

// ---- 生命周期 / 探测 ----
int  wlan_init(void);                 // 探测已注册无线网卡; 无硬件 present=0 且返回 0 (非错误)
void wlan_poll(void);                 // 推进扫描状态机 (周期调用)
void wlan_radio_set(int on);          // 显式开关射频; 关闭即停扫描并释放链路
void wlan_get_status(wlan_status_t* out);
const char* wlan_error_string(int err);   // 业务化文案 (不裸露错误码)

// ---- 扫描 (有时限, 非阻塞受理) ----
int  wlan_scan_request(int seconds);  // 1..61 秒, 0 视为默认 8 秒; 0 受理, 负错误码
int  wlan_scan_cancel(void);          // 请求停止扫描
int  wlan_scan_count(void);           // 当前可用网络数量
int  wlan_scan_get(int index, wlan_ap_t* out);   // 读取第 index 条; 0 成功

// ---- 连接 / 断开 (用户显式发起) ----
int  wlan_connect(const char* ssid, const char* password);  // 0 已受理(异步); 负错误码
int  wlan_disconnect(void);

// ---- 驱动上报接口 (由无线驱动调用) ----
void wlan_report_ap(const char* ssid, int hidden, int rssi, int enc);  // 上报一个发现网络
void wlan_report_connected(int ok, const char* ssid, int rssi);        // 上报连接结果

#endif // NET_WIFI_H

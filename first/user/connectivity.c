// connectivity.c - Settings 面板: 有线/无线网络与蓝牙控制
//
// 视图 (CONN_VIEW_*): 网络-有线 / 网络-无线 / 蓝牙。有线与蓝牙沿用既有交互;
// 无线视图提供适配器状态、射频开关、限时扫描、可用网络列表、SSID 选择与
// 密码行编辑、连接/断开。所有结果以业务化文案呈现, 不裸露内部错误码。
#include "connectivity.h"
#include "net.h"
#include "net_wifi.h"
#include "bt.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "kb.h"
#include "idt.h"

static int px,py,pw,ph,action,selected,first;
static const char* notice;

// ---- 无线密码行编辑 (仅内存持有, 不明文回显/不落日志) ----
static int  wp_mode;                 // 1 = 正在输入无线密码
static char wp_buf[65];
static int  wp_len;
static int  wp_target;               // 待连接的网络索引

static int row_h(void){int r=theme_get_font_h(FONT_TOKEN_BODY)+8;return r<28?28:r;}
static int device_rows(void){int n=(ph-6*row_h())/(2*row_h());return n>0?n:0;}
static int wifi_rows(void){int n=(ph-7*row_h())/(2*row_h());return n>0?n:0;}
static void visible(void){
    int n=bt_device_count(),rows=device_rows();
    if(selected>=n)selected=n?n-1:0;if(selected<0)selected=0;
    if(first>selected)first=selected;
    if(rows>0&&selected>=first+rows)first=selected-rows+1;
}
static void wifi_visible(void){
    int n=wlan_scan_count(),rows=wifi_rows();
    if(selected>=n)selected=n?n-1:0;if(selected<0)selected=0;
    if(first>selected)first=selected;
    if(rows>0&&selected>=first+rows)first=selected-rows+1;
}
static void number(uint32_t n,char* out){
    char b[12];int p=0;do{b[p++]=(char)('0'+n%10);n/=10;}while(n);
    int j=0;while(p)out[j++]=b[--p];out[j]=0;
}
static void snumber(int v,char* out){
    int j=0;if(v<0){out[j++]='-';v=-v;}
    char b[12];int p=0;do{b[p++]=(char)('0'+v%10);v/=10;}while(v);
    while(p)out[j++]=b[--p];out[j]=0;
}
static void scopy(char* d,const char* s,int cap){int i=0;if(s)for(;s[i]&&i<cap-1;i++)d[i]=s[i];d[i]=0;}
static void label(int x,int y,const char* text,int w,uint8_t fg){
    cjk_ui_text_ellipsis_over(x,y,text,w,fg);
}
static void button(int index,int x,int y,int w,const char* text,int enabled){
    uint8_t bg=theme_get_color_idx(!enabled?COLOR_DISABLED:action==index?COLOR_ACCENT:COLOR_FIELD);
    uint8_t fg=theme_get_color_idx(!enabled?COLOR_FG_SOFT:action==index?COLOR_ON_ACCENT:COLOR_FG);
    gfx_fill_round_idx(x,y,x+w-1,y+row_h()-5,4,bg);
    cjk_ui_text_ellipsis(x+7,y+2,text,w-14,fg,bg);
}

// ---------------- 状态文案 ----------------
static const char* network_state(const net_status_t* s){
    if(!s->nic_present)return "未检测到支持的网卡";
    if(!s->enabled)return "网络已关闭";
    if(!s->link_up)return "网线未连接或虚拟网卡已断开";
    if(s->ip[0]|s->ip[1]|s->ip[2]|s->ip[3])return "已获得网络地址";
    if(net_dhcp_progress()==0)return "正在获取地址...";
    if(net_dhcp_progress()<0)return "获取地址失败，可重试";
    return "尚未配置地址";
}
static const char* bluetooth_state(const bt_status_t* s){
    if(s->initializing)return "正在检测适配器...";
    if(s->pairing)return "请在 Windows 完成配对确认";
    if(s->cancelling)return "正在停止搜索...";
    if(!s->present)return "未检测到支持的蓝牙适配器";
    if(!s->powered)return "蓝牙会话已关闭";
    if(s->scanning)return "正在搜索附近设备...";
    return s->host_bridge?"Windows 蓝牙桥接已就绪":"HCI 蓝牙适配器已就绪";
}
static const char* wifi_state(const wlan_status_t* w){
    if(!w->present)return "未检测到支持的无线网卡";
    if(!w->radio_on)return "无线网络已关闭";
    if(w->scan==WLAN_SCAN_RUNNING)return "正在扫描无线网络...";
    if(w->scan==WLAN_SCAN_STOPPING)return "正在停止扫描...";
    if(w->connecting)return "正在连接...";
    if(w->connected)return "已连接无线网络";
    if(w->last_error)return wlan_error_string(w->last_error);
    return "无线网络就绪";
}
static const char* wifi_enc_str(wlan_enc_t e){
    switch(e){
        case WLAN_ENC_OPEN:return "开放";
        case WLAN_ENC_WEP:return "WEP";
        case WLAN_ENC_WPA:return "WPA";
        case WLAN_ENC_WPA2:return "WPA2";
        default:return "未知加密";
    }
}
static void wifi_rssi_str(int rssi,char* out){
    if(rssi==WLAN_RSSI_UNKNOWN)scopy(out,"信号未知",16);
    else{char n[12];snumber(rssi,n);int j=0;for(int i=0;n[i]&&j<14;i++)out[j++]=n[i];out[j++]='d';out[j++]='B';out[j++]='m';out[j]=0;}
}

// ---------------- 打开 / 激活 ----------------
void connectivity_open(void){action=selected=first=0;notice=0;wp_mode=0;wp_len=0;wp_buf[0]=0;wlan_init();}

static void activate(int bluetooth,int index){
    notice=0;
    if(!bluetooth){
        net_status_t s;net_get_status(&s);
        if(!s.nic_present){notice="未找到驱动支持的网卡";return;}
        if(index==1&&(!s.enabled||!s.link_up)){notice="请先开启网络并连接网线";return;}
        int r=index==0?net_set_enabled(!s.enabled):net_dhcp_start();
        notice=r<0?"操作未完成，请检查连接":index==0?"网络状态已更新":"已请求重新获取地址";
    }else{
        bt_status_t s;bt_get_status(&s);int result=0;
        if(s.pairing){notice="请先完成 Windows 配对确认";return;}
        if(index==1&&(!s.powered||s.cancelling)){notice="请等待适配器就绪";return;}
        if(index==2){
            bt_dev_t d;
            if(!s.host_bridge||!s.powered||s.scanning||s.cancelling||bt_device_get(selected,&d)!=0){notice="请先搜索并选择可配对设备";return;}
            if(d.paired){notice="所选设备已在 Windows 配对";return;}
        }
        if(index==0){
            if(s.powered||s.initializing){bt_power_off();notice="已关闭本系统的蓝牙会话";}
            else {result=bt_power_on();notice="正在检测适配器...";}
        }else if(index==1){
            result=s.scanning?bt_scan_cancel():bt_scan_request(8);
            if(result==0){notice=s.scanning?"已请求停止搜索":"搜索完成后可选择设备";selected=first=0;}
        }else{
            result=bt_pair_request(selected);
            if(result==0)notice="请在 Windows 确认配对";
        }
        if(result<0)notice=bt_error_string(-result);
    }
}

// ---------------- 无线交互 ----------------
static void wifi_activate(int index){
    notice=0;
    wlan_status_t w;wlan_get_status(&w);
    if(index==0){
        if(!w.present){notice=wlan_error_string(WLAN_ERR_NO_ADAPTER);return;}
        wlan_radio_set(!w.radio_on);
        notice=w.radio_on?"已关闭无线网络":"已开启无线网络";
    }else if(index==1){
        if(!w.present){notice=wlan_error_string(WLAN_ERR_NO_ADAPTER);return;}
        if(!w.radio_on){notice=wlan_error_string(WLAN_ERR_OFF);return;}
        if(w.scan==WLAN_SCAN_RUNNING){wlan_scan_cancel();notice="正在停止扫描...";}
        else if(w.scan==WLAN_SCAN_IDLE){int r=wlan_scan_request(0);notice=r==0?"正在扫描无线网络...":wlan_error_string(-r);}
    }else{
        if(w.connected){wlan_disconnect();notice="已断开无线连接";return;}
        if(!w.present){notice=wlan_error_string(WLAN_ERR_NO_ADAPTER);return;}
        wlan_ap_t ap;
        if(wlan_scan_get(selected,&ap)!=0){notice=wlan_error_string(WLAN_ERR_ARGUMENT);return;}
        if(ap.enc!=WLAN_ENC_OPEN&&ap.enc!=WLAN_ENC_UNKNOWN){
            wp_mode=1;wp_len=0;wp_buf[0]=0;wp_target=selected;notice="请输入无线密码，回车连接";
        }else{
            int r=wlan_connect(ap.ssid,"");
            notice=r==0?"正在连接...":wlan_error_string(-r);
        }
    }
}
static void wifi_submit_password(void){
    wlan_ap_t ap;
    if(wlan_scan_get(wp_target,&ap)!=0){wp_mode=0;notice=wlan_error_string(WLAN_ERR_ARGUMENT);return;}
    wp_buf[wp_len]=0;
    int r=wlan_connect(ap.ssid,wp_buf);
    wp_mode=0;wp_len=0;wp_buf[0]=0;
    notice=r==0?"正在连接...":wlan_error_string(-r);
}
static int wifi_key(int key){
    if(wp_mode){
        if(key==27){wp_mode=0;wp_len=0;wp_buf[0]=0;notice="已取消";return 1;}
        if(key==8){if(wp_len>0)wp_len--;return 1;}
        if(key==13){wifi_submit_password();return 1;}
        if(key>=32&&key<=126&&wp_len<64){wp_buf[wp_len++]=(char)key;return 1;}
        return 1;
    }
    if(key==KEY_LEFT||key==KEY_RIGHT){action=(action+(key==KEY_RIGHT?1:2))%3;return 1;}
    if(key==KEY_UP||key==KEY_DOWN){selected+=key==KEY_UP?-1:1;wifi_visible();return 1;}
    if(key==KEY_ENTER||key==' '){wifi_activate(action);return 1;}
    return 0;
}

// ---------------- 蓝牙键盘 ----------------
static int bt_key(int key){
    if(key==KEY_LEFT||key==KEY_RIGHT){action=(action+(key==KEY_RIGHT?1:2))%3;return 1;}
    if(key==KEY_UP||key==KEY_DOWN){selected+=key==KEY_UP?-1:1;visible();return 1;}
    if(key==KEY_ENTER||key==' '){activate(1,action);return 1;}
    return 0;
}

// ---------------- 绘制 ----------------
void connectivity_draw(int view,int x,int y,int w,int h){
    px=x;py=y;pw=w;ph=h;
    int row=row_h(),half=(w-24)/2;
    uint8_t fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT);

    if(view==CONN_VIEW_BLUETOOTH){
        bt_status_t s;bt_get_status(&s);
        label(x+8,y+4,"蓝牙",w-16,fg);
        label(x+8,y+row+2,bluetooth_state(&s),w-16,soft);
        button(0,x+8,y+2*row,half,s.powered||s.initializing?"关闭蓝牙":"检测并开启",!s.pairing);
        button(1,x+16+half,y+2*row,half,s.scanning?"停止搜索":"搜索设备",s.powered&&!s.pairing&&!s.cancelling);
        label(x+8,y+3*row+2,s.n_devices?"设备列表（上下选择）":"尚未发现设备",w-16,soft);
        visible();int rows=device_rows();
        for(int i=0;i<rows&&first+i<s.n_devices;i++){
            bt_dev_t d;if(bt_device_get(first+i,&d)!=0)break;
            int yy=y+(4+2*i)*row;uint8_t bg=theme_get_color_idx(first+i==selected?COLOR_HOVER:COLOR_BG_PANEL);
            gfx_fill_round_idx(x+6,yy,x+w-7,yy+2*row-5,4,bg);
            label(x+12,yy+2,d.name[0]?d.name:"蓝牙设备",w-24,fg);
            char addr[20];bt_addr_str(d.addr,addr);
            label(x+12,yy+row,addr,w-24,soft);
        }
        bt_dev_t d;int has=bt_device_get(selected,&d)==0;
        button(2,x+8,y+h-2*row,w-16,has&&d.paired?"已配对（由 Windows 管理）":"配对所选设备",
               s.host_bridge&&s.powered&&!s.scanning&&!s.pairing&&has&&!d.paired);
        const char* hint=notice?notice:s.last_error?bt_error_string(s.last_error):
            s.host_bridge?"经典蓝牙；配对确认在 Windows":s.present?"当前接口支持发现；USB 驱动待支持":"真机需 HCI 设备；虚拟机可用桥接";
        label(x+8,y+h-row+2,hint,w-16,soft);
        return;
    }

    if(view==CONN_VIEW_WIRELESS){
        wlan_status_t s;wlan_get_status(&s);
        label(x+8,y+4,"无线网络",w-16,fg);
        label(x+8,y+row+2,wifi_state(&s),w-16,soft);
        button(0,x+8,y+2*row,half,s.radio_on?"关闭无线":"开启无线",s.present);
        button(1,x+16+half,y+2*row,half,s.scan==WLAN_SCAN_RUNNING?"停止扫描":"扫描网络",s.present&&s.radio_on);
        if(!s.present){
            label(x+8,y+3*row+2,"未检测到支持的无线网卡",w-16,soft);
            label(x+8,y+h-row+2,"本机无可用无线适配器，有线网络仍可使用",w-16,soft);
            return;
        }
        if(s.connected){
            char bc[64];scopy(bc,"已连接：",sizeof(bc));
            int j=0;while(bc[j])j++;for(int i=0;s.ssid[i]&&j<60;i++)bc[j++]=s.ssid[i];bc[j]=0;
            label(x+8,y+3*row+2,bc,w-16,soft);
        }else{
            label(x+8,y+3*row+2,s.scan==WLAN_SCAN_RUNNING?"正在扫描无线网络...":"可用网络（上下选择）",w-16,soft);
        }
        wifi_visible();int rows=wifi_rows();int n=wlan_scan_count();
        for(int i=0;i<rows&&first+i<n;i++){
            wlan_ap_t ap;if(wlan_scan_get(first+i,&ap)!=0)break;
            int yy=y+(4+2*i)*row;uint8_t bg=theme_get_color_idx(first+i==selected?COLOR_HOVER:COLOR_BG_PANEL);
            gfx_fill_round_idx(x+6,yy,x+w-7,yy+2*row-5,4,bg);
            label(x+12,yy+2,ap.ssid[0]?ap.ssid:(ap.hidden?"（隐藏网络）":"（未知网络）"),w-24,fg);
            char detail[48];char rs[16];wifi_rssi_str(ap.rssi,rs);
            int j=0;const char* e=wifi_enc_str(ap.enc);
            for(int k=0;e[k]&&j<18;k++)detail[j++]=e[k];
            if(j<42){detail[j++]=' ';detail[j++]=' ';}
            for(int k=0;rs[k]&&j<46;k++)detail[j++]=rs[k];
            detail[j]=0;
            if(ap.connected)label(x+12,yy+row,"已连接",w-24,soft);
            else label(x+12,yy+row,detail,w-24,soft);
        }
        if(wp_mode){
            char stars[70];for(int i=0;i<wp_len&&i<64;i++)stars[i]='*';stars[wp_len<64?wp_len:64]=0;
            label(x+8,y+h-3*row,"无线密码：",w-16,soft);
            label(x+8+72,y+h-3*row,stars,w-80,fg);
            label(x+8,y+h-row+2,"回车连接，Esc 取消",w-16,soft);
        }else{
            button(2,x+8,y+h-2*row,w-16,s.connected?"断开连接":"连接所选网络",
                   s.present&&(s.connected||n>0)&&s.scan!=WLAN_SCAN_RUNNING);
            label(x+8,y+h-row+2,notice?notice:"上下选择网络，回车连接",w-16,soft);
        }
        return;
    }

    // ---- 有线 (CONN_VIEW_WIRED) ----
    {
        net_status_t s;net_get_status(&s);char ip[16],mask[16],gw[16],dns[16],rx[16],tx[16];
        net_ip_str(s.ip,ip);net_ip_str(s.mask,mask);net_ip_str(s.gw,gw);net_ip_str(s.dns,dns);
        number(s.rx_packets,rx);number(s.tx_packets,tx);
        label(x+8,y+4,"网络",w-16,fg);
        label(x+8,y+row+2,network_state(&s),w-16,soft);
        const char* names[]={"适配器","IPv4","子网掩码","网关","DNS","接收包","发送包"};
        const char* values[]={s.nic_present?s.nic_name:"无",ip,mask,gw,dns,rx,tx};
        int rows=(h-4*row)/row;if(rows>7)rows=7;
        for(int i=0;i<rows;i++){
            int yy=y+(i+2)*row+2,lw=w/3;
            label(x+8,yy,names[i],lw-8,soft);label(x+lw,yy,values[i],w-lw-8,fg);
        }
        button(0,x+8,y+h-2*row,half,s.enabled?"关闭网络":"开启网络",s.nic_present);
        button(1,x+16+half,y+h-2*row,half,"重新获取地址",s.nic_present&&s.enabled&&s.link_up);
        label(x+8,y+h-row+2,notice?notice:"左右选择，回车执行",w-16,soft);
    }
}

// ---------------- 键盘 / 鼠标 ----------------
int connectivity_key(int view,int key){
    if(view==CONN_VIEW_BLUETOOTH)return bt_key(key);
    if(view==CONN_VIEW_WIRELESS)return wifi_key(key);
    // 有线
    if(key==KEY_LEFT||key==KEY_RIGHT){action=(action+(key==KEY_RIGHT?1:1))%2;return 1;}
    if(key==KEY_ENTER||key==' '){activate(0,action);return 1;}
    return 0;
}

int connectivity_mouse(int view,int x,int y){
    if(x<px||x>=px+pw||y<py||y>=py+ph)return 0;
    int row=row_h();

    if(view==CONN_VIEW_BLUETOOTH){
        int half=(pw-24)/2,by=py+2*row;
        if(y>=by&&y<by+row-4){
            if(x>=px+8&&x<px+8+half)action=0;
            else if(x>=px+16+half&&x<px+16+2*half)action=1;
            else return 1;
            activate(1,action);return 1;
        }
        if(y>=py+ph-2*row&&y<py+ph-row-4){action=2;activate(1,2);return 1;}
        int item=(y-py-4*row)/(2*row);
        if(y>=py+4*row&&item<device_rows()&&first+item<bt_device_count())selected=first+item;
        return 1;
    }

    if(view==CONN_VIEW_WIRELESS){
        int half=(pw-24)/2,by=py+2*row;
        if(y>=by&&y<by+row-4){
            if(x>=px+8&&x<px+8+half)action=0;
            else if(x>=px+16+half&&x<px+16+2*half)action=1;
            else return 1;
            wifi_activate(action);return 1;
        }
        if(!wp_mode&&y>=py+ph-2*row&&y<py+ph-row-4){action=2;wifi_activate(2);return 1;}
        int item=(y-py-4*row)/(2*row);
        if(y>=py+4*row&&item<wifi_rows()&&first+item<wlan_scan_count())selected=first+item;
        return 1;
    }

    // 有线
    int half=(pw-24)/2,by=py+ph-2*row;
    if(y>=by&&y<by+row-4){
        if(x>=px+8&&x<px+8+half)action=0;
        else if(x>=px+16+half&&x<px+16+2*half)action=1;
        else return 1;
        activate(0,action);return 1;
    }
    return 1;
}

int connectivity_tick(void){
    static uint32_t when,last;uint32_t now=get_ticks();
    bt_poll();
    wlan_poll();
    if((uint32_t)(now-when)<250)return 0;when=now;
    net_status_t n;bt_status_t b;wlan_status_t w;
    net_get_status(&n);bt_get_status(&b);wlan_get_status(&w);
    uint32_t hash=n.nic_present+3*n.enabled+7*n.link_up+11*net_dhcp_progress();
    for(int i=0;i<4;i++)hash=hash*33+n.ip[i];
    hash=hash*33+b.present;hash=hash*33+b.powered;hash=hash*33+b.initializing;
    hash=hash*33+b.scanning;hash=hash*33+b.cancelling;hash=hash*33+b.pairing;
    hash=hash*33+b.n_devices;hash=hash*33+b.last_error;hash=hash*33+b.host_bridge;
    for(int i=0;i<b.n_devices;i++){
        bt_dev_t d;if(bt_device_get(i,&d)!=0)break;
        hash=hash*33+d.paired;hash=hash*33+d.connected;
        for(int j=0;d.name[j];j++)hash=hash*33+(uint8_t)d.name[j];
    }
    hash=hash*33+w.present;hash=hash*33+w.radio_on;hash=hash*33+w.scan;
    hash=hash*33+w.connecting;hash=hash*33+w.connected;hash=hash*33+w.n_aps;
    hash=hash*33+w.last_error;for(int j=0;w.ssid[j];j++)hash=hash*33+(uint8_t)w.ssid[j];
    if(last==hash)return 0;last=hash;return 1;
}
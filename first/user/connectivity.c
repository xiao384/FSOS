// Real network / Bluetooth controls shared by the Settings window.
#include "connectivity.h"
#include "net.h"
#include "bt.h"
#include "gfx.h"
#include "cjk.h"
#include "theme_api.h"
#include "kb.h"
#include "idt.h"

static int px,py,pw,ph,action,selected,first;
static const char* notice;
static int row_h(void){int r=theme_get_font_h(FONT_TOKEN_BODY)+8;return r<28?28:r;}
static int device_rows(void){int n=(ph-6*row_h())/(2*row_h());return n>0?n:0;}
static void visible(void){
    int n=bt_device_count(),rows=device_rows();
    if(selected>=n)selected=n?n-1:0;if(selected<0)selected=0;
    if(first>selected)first=selected;
    if(rows>0&&selected>=first+rows)first=selected-rows+1;
}
static void number(uint32_t n,char* out){
    char b[12];int p=0;do{b[p++]=(char)('0'+n%10);n/=10;}while(n);
    int j=0;while(p)out[j++]=b[--p];out[j]=0;
}
static void label(int x,int y,const char* text,int w,uint8_t fg){
    cjk_ui_text_ellipsis_over(x,y,text,w,fg);
}
static void button(int index,int x,int y,int w,const char* text,int enabled){
    uint8_t bg=theme_get_color_idx(!enabled?COLOR_DISABLED:action==index?COLOR_ACCENT:COLOR_FIELD);
    uint8_t fg=theme_get_color_idx(!enabled?COLOR_FG_SOFT:action==index?COLOR_ON_ACCENT:COLOR_FG);
    gfx_fill_round_idx(x,y,x+w-1,y+row_h()-5,4,bg);
    cjk_ui_text_ellipsis(x+7,y+2,text,w-14,fg,bg);
}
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
void connectivity_open(void){action=selected=first=0;notice=0;}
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
void connectivity_draw(int bluetooth,int x,int y,int w,int h){
    px=x;py=y;pw=w;ph=h;
    int row=row_h(),half=(w-24)/2;
    uint8_t fg=theme_get_color_idx(COLOR_FG),soft=theme_get_color_idx(COLOR_FG_SOFT);
    label(x+8,y+4,bluetooth?"蓝牙":"网络",w-16,fg);
    if(!bluetooth){
        net_status_t s;net_get_status(&s);char ip[16],mask[16],gw[16],dns[16],rx[16],tx[16];
        net_ip_str(s.ip,ip);net_ip_str(s.mask,mask);net_ip_str(s.gw,gw);net_ip_str(s.dns,dns);
        number(s.rx_packets,rx);number(s.tx_packets,tx);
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
    }else{
        bt_status_t s;bt_get_status(&s);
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
    }
}
int connectivity_key(int bluetooth,int key){
    if(key==KEY_LEFT||key==KEY_RIGHT){action=(action+(key==KEY_RIGHT?1:(bluetooth?2:1)))%(bluetooth?3:2);return 1;}
    if(bluetooth&&(key==KEY_UP||key==KEY_DOWN)){selected+=key==KEY_UP?-1:1;visible();return 1;}
    if(key==KEY_ENTER||key==' '){activate(bluetooth,action);return 1;}
    return 0;
}
int connectivity_mouse(int bluetooth,int x,int y){
    if(x<px||x>=px+pw||y<py||y>=py+ph)return 0;
    int row=row_h(),half=(pw-24)/2,by=bluetooth?py+2*row:py+ph-2*row;
    if(y>=by&&y<by+row-4){
        if(x>=px+8&&x<px+8+half)action=0;
        else if(x>=px+16+half&&x<px+16+2*half)action=1;
        else return 1;
        activate(bluetooth,action);return 1;
    }
    if(bluetooth){
        if(y>=py+ph-2*row&&y<py+ph-row-4){action=2;activate(1,2);return 1;}
        int item=(y-py-4*row)/(2*row);
        if(y>=py+4*row&&item<device_rows()&&first+item<bt_device_count())selected=first+item;
    }
    return 1;
}
int connectivity_tick(void){
    static uint32_t when,last;uint32_t now=get_ticks();
    bt_poll();
    if((uint32_t)(now-when)<250)return 0;when=now;
    net_status_t n;bt_status_t b;net_get_status(&n);bt_get_status(&b);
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
    if(last==hash)return 0;last=hash;return 1;
}

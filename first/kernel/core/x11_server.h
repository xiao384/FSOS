// x11_server.h - X11 服务器协议子集 (B1-T3)
//
// Chrome 经 socket(AF_UNIX) 连接 FSOS 内置 X11 服务器, 发送 X11 协议请求。
// 本模块解码核心请求 (CreateWindow/MapWindow/PutImage/...), 编码输入事件
// (KeyPress/ButtonPress/MotionNotify), 管理窗口/GC/Pixmap/Atom 资源。
#ifndef X11_SERVER_H
#define X11_SERVER_H

#include <stdint.h>

// X11 服务器配置
#define X11_SERVER_MAX_CLIENTS   8
#define X11_SERVER_MAX_WINDOWS   256
#define X11_SERVER_MAX_GCS       128
#define X11_SERVER_MAX_PIXMAPS   128
#define X11_SERVER_MAX_ATOMS     256
#define X11_SERVER_RECV_BUF      65536
#define X11_SERVER_EVENT_BUF     4096
#define X11_ATOM_NAME_MAX        64

// X11 请求 major opcode (常用子集)
enum {
    X11_OP_CREATE_WINDOW        = 1,
    X11_OP_CHANGE_WINDOW_ATTRS  = 2,
    X11_OP_GET_WINDOW_ATTRS     = 3,
    X11_OP_DESTROY_WINDOW       = 4,
    X11_OP_MAP_WINDOW           = 8,
    X11_OP_UNMAP_WINDOW         = 10,
    X11_OP_CONFIGURE_WINDOW     = 12,
    X11_OP_GET_GEOMETRY         = 14,
    X11_OP_QUERY_TREE           = 15,
    X11_OP_INTERN_ATOM          = 16,
    X11_OP_GET_ATOM_NAME        = 17,
    X11_OP_CHANGE_PROPERTY      = 18,
    X11_OP_GET_PROPERTY         = 20,
    X11_OP_OPEN_FONT            = 45,
    X11_OP_CLOSE_FONT           = 46,
    X11_OP_LIST_FONTS           = 49,
    X11_OP_CREATE_PIXMAP        = 53,
    X11_OP_FREE_PIXMAP          = 54,
    X11_OP_CREATE_GC            = 55,
    X11_OP_CHANGE_GC            = 56,
    X11_OP_FREE_GC              = 60,
    X11_OP_CLEAR_AREA           = 61,
    X11_OP_COPY_AREA            = 62,
    X11_OP_POLY_FILL_RECT       = 70,
    X11_OP_PUT_IMAGE            = 72,
    X11_OP_GET_IMAGE            = 73,
    X11_OP_QUERY_EXTENSION      = 98,
    X11_OP_LIST_EXTENSIONS      = 99
};

// X11 事件类型
enum {
    X11_EV_KEY_PRESS      = 2,
    X11_EV_KEY_RELEASE    = 3,
    X11_EV_BUTTON_PRESS   = 4,
    X11_EV_BUTTON_RELEASE = 5,
    X11_EV_MOTION_NOTIFY  = 6,
    X11_EV_EXPOSE         = 12,
    X11_EV_MAP_NOTIFY     = 19,
    X11_EV_UNMAP_NOTIFY   = 18,
    X11_EV_DESTROY_NOTIFY = 17,
    X11_EV_CLIENT_MESSAGE = 33
};

// 初始化 X11 服务器
void x11_server_init(void);

// 接收客户端数据, 解码 X11 请求
// client_idx: 客户端索引 (0..X11_SERVER_MAX_CLIENTS-1)
// 返回处理的字节数, -1 错误
int x11_server_on_data(int client_idx, const uint8_t* data, int len);

// 注入键盘事件 (FSOS 键盘 -> X11 KeyPress/KeyRelease)
void x11_server_inject_key(int keycode, int pressed);

// 注入鼠标事件 (FSOS 鼠标 -> X11 ButtonPress/ButtonRelease/MotionNotify)
void x11_server_inject_mouse(int x, int y, int button, int pressed);

// 从事件输出缓冲区取出事件字节流 (供通过 socket 回送 Chrome)
// 返回事件字节数, 0 无事件
int x11_server_poll_event(uint8_t* out, int cap);

// 拉取脏区供上屏, 返回 1 有脏区, 0 无
int x11_server_get_dirty_rect(int* x0, int* y0, int* x1, int* y1);

// 清除脏区 (gfx_flip 后调用)
void x11_server_clear_dirty(void);

// 标记脏区
void x11_server_mark_dirty(int x0, int y0, int x1, int y1);

// 客户端退出时回收资源
void x11_server_cleanup_client(int client_idx);

// 重置服务器 (测试用)
void x11_server_reset(void);

// ---- 查询接口 (测试/B1-T4 用) ----

// InternAtom 查询
uint32_t x11_server_intern_atom(const char* name);

// 查询 Window 是否已 mapped
int x11_server_window_mapped(uint32_t window_id);

// 查询 Window 是否存在
int x11_server_window_exists(uint32_t window_id);

// 查询 GC 是否存在
int x11_server_gc_exists(uint32_t gc_id);

// 查询 Pixmap 是否存在
int x11_server_pixmap_exists(uint32_t pixmap_id);

// 获取 Window 几何信息
int x11_server_window_geometry(uint32_t window_id, int* x, int* y, int* w, int* h);

// 获取 GC 颜色
int x11_server_gc_colors(uint32_t gc_id, uint32_t* fg, uint32_t* bg);

// 设置 GC 颜色 (PutImage 桥接用)
void x11_server_gc_set_colors(uint32_t gc_id, uint32_t fg, uint32_t bg);

// 获取 PutImage 像素数据 (B1-T4 桥接用)
// 将最近 PutImage 的像素写入 out_buf (RGBA), 返回像素数
int x11_server_get_putimage(uint32_t* out_x, uint32_t* out_y,
                            uint32_t* out_w, uint32_t* out_h,
                            uint8_t* out_buf, int buf_cap);

// ---- T2.1: 首窗检测与事件回送 ----

// 客户端接入 (X11 连接建立时调用): 分配客户端槽并重置首窗标志
void x11_server_on_client_connect(int client_idx);

// 产生 MapNotify(19) 事件并入事件队列
void x11_server_emit_map_notify(int client_idx, uint32_t window_id);

// 产生 Expose(12) 事件并入事件队列
void x11_server_emit_expose(int client_idx, uint32_t window_id,
                            int x, int y, int w, int h);

// 该客户端是否已出现首窗 (MapWindow 或首个 PutImage 兜底置位)
int x11_server_first_window_flag(int client_idx);

// ---- T2.2: 焦点表与滚轮注入 ----

// 注入滚轮事件 (button 4=上滚 / 5=下滚), 产生 ButtonPress+ButtonRelease
void x11_server_inject_scroll(int x, int y, int button);

// 设置客户端输入焦点窗口
void x11_server_set_focus(int client_idx, uint32_t window_id);

// 取客户端输入焦点窗口 (返回 1 有焦点 / 0 无)
int x11_server_get_focus(int client_idx, uint32_t* out_window);

#endif // X11_SERVER_H
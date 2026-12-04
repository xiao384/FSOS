// x11_server.c - X11 服务器协议子集实现 (B1-T3)
//
// 解码 Chrome 发出的 X11 协议请求, 编码 FSOS 输入事件回送 Chrome。
// 请求格式: opcode(1) + minor(1) + length(2, 4字节单位) + data...
// 事件格式: type(1) + detail(1) + seq(2) + data... (固定 32 字节)
#include "x11_server.h"
#include "x11_resource.h"
#include "syslog.h"
#include "gfx.h"
#include <stddef.h>
#include <string.h>

typedef struct {
    int      in_use;
    uint32_t id;
    int      mapped;
    int      x, y, w, h;
    uint32_t parent;
} x11_window_t;

typedef struct {
    int      in_use;
    uint32_t id;
    uint32_t foreground;
    uint32_t background;
} x11_gc_t;

typedef struct {
    int      in_use;
    uint32_t id;
    int      w, h;
    int      depth;
} x11_pixmap_t;

typedef struct {
    int      in_use;
    uint32_t id;
    char     name[X11_ATOM_NAME_MAX];
} x11_atom_t;

typedef struct {
    int      in_use;
    int      setup_done;
    int      first_window;
    uint32_t sequence;
    uint8_t  recv_buf[X11_SERVER_RECV_BUF];
    int      recv_len;
} x11_client_t;

static x11_client_t  g_clients[X11_SERVER_MAX_CLIENTS];

// T2.2: 每客户端焦点表
typedef struct {
    uint32_t focus_window;
    int      in_use;
} x11_focus_t;
static x11_focus_t   g_focus[X11_SERVER_MAX_CLIENTS];
static x11_window_t  g_windows[X11_SERVER_MAX_WINDOWS];
static x11_gc_t      g_gcs[X11_SERVER_MAX_GCS];
static x11_pixmap_t  g_pixmaps[X11_SERVER_MAX_PIXMAPS];
static x11_atom_t    g_atoms[X11_SERVER_MAX_ATOMS];

static uint8_t g_event_buf[X11_SERVER_EVENT_BUF];
static int     g_event_len;

static int     g_dirty_valid;
static int     g_dirty_x0, g_dirty_y0, g_dirty_x1, g_dirty_y1;

// PutImage 缓存 (B1-T4 桥接用)
static uint32_t g_putimage_x, g_putimage_y, g_putimage_w, g_putimage_h;
static uint8_t  g_putimage_buf[512 * 512 * 4];
static int      g_putimage_valid;

// ---- 内部辅助 ----

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24));
}

static x11_window_t* win_find(uint32_t id) {
    for (int i = 0; i < X11_SERVER_MAX_WINDOWS; i++)
        if (g_windows[i].in_use && g_windows[i].id == id) return &g_windows[i];
    return 0;
}

static x11_window_t* win_alloc(uint32_t id) {
    for (int i = 0; i < X11_SERVER_MAX_WINDOWS; i++) {
        if (!g_windows[i].in_use) {
            g_windows[i].in_use = 1;
            g_windows[i].id = id;
            g_windows[i].mapped = 0;
            g_windows[i].x = g_windows[i].y = 0;
            g_windows[i].w = g_windows[i].h = 1;
            g_windows[i].parent = 0;
            return &g_windows[i];
        }
    }
    return 0;
}

static x11_gc_t* gc_find(uint32_t id) {
    for (int i = 0; i < X11_SERVER_MAX_GCS; i++)
        if (g_gcs[i].in_use && g_gcs[i].id == id) return &g_gcs[i];
    return 0;
}

static x11_gc_t* gc_alloc(uint32_t id) {
    for (int i = 0; i < X11_SERVER_MAX_GCS; i++) {
        if (!g_gcs[i].in_use) {
            g_gcs[i].in_use = 1;
            g_gcs[i].id = id;
            g_gcs[i].foreground = 0;
            g_gcs[i].background = 0;
            return &g_gcs[i];
        }
    }
    return 0;
}

static x11_pixmap_t* px_find(uint32_t id) {
    for (int i = 0; i < X11_SERVER_MAX_PIXMAPS; i++)
        if (g_pixmaps[i].in_use && g_pixmaps[i].id == id) return &g_pixmaps[i];
    return 0;
}

static x11_pixmap_t* px_alloc(uint32_t id) {
    for (int i = 0; i < X11_SERVER_MAX_PIXMAPS; i++) {
        if (!g_pixmaps[i].in_use) {
            g_pixmaps[i].in_use = 1;
            g_pixmaps[i].id = id;
            g_pixmaps[i].w = g_pixmaps[i].h = 1;
            g_pixmaps[i].depth = 24;
            return &g_pixmaps[i];
        }
    }
    return 0;
}

static x11_atom_t* atom_find_by_name(const char* name) {
    for (int i = 0; i < X11_SERVER_MAX_ATOMS; i++)
        if (g_atoms[i].in_use && strcmp(g_atoms[i].name, name) == 0) return &g_atoms[i];
    return 0;
}

static x11_atom_t* atom_alloc(const char* name) {
    for (int i = 0; i < X11_SERVER_MAX_ATOMS; i++) {
        if (!g_atoms[i].in_use) {
            g_atoms[i].in_use = 1;
            g_atoms[i].id = X11_RESOURCE_ID_BASE + 0x10000 + (uint32_t)i;
            strncpy(g_atoms[i].name, name, X11_ATOM_NAME_MAX - 1);
            g_atoms[i].name[X11_ATOM_NAME_MAX - 1] = 0;
            return &g_atoms[i];
        }
    }
    return 0;
}

static void event_push(const uint8_t* evt, int len) {
    if (g_event_len + len > X11_SERVER_EVENT_BUF) return;
    memcpy(g_event_buf + g_event_len, evt, len);
    g_event_len += len;
}

static void x11_wr16(uint8_t* p, uint16_t value) {
    p[0] = (uint8_t)value; p[1] = (uint8_t)(value >> 8);
}

static void x11_wr32(uint8_t* p, uint32_t value) {
    p[0] = (uint8_t)value; p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16); p[3] = (uint8_t)(value >> 24);
}

static void request_error(x11_client_t* cli, uint8_t opcode,
                          uint8_t error, uint32_t value) {
    uint8_t reply[32] = {0};
    reply[1] = error;
    x11_wr16(reply + 2, (uint16_t)cli->sequence);
    x11_wr32(reply + 4, value);
    reply[10] = opcode; /* Core requests have minor opcode zero. */
    event_push(reply, sizeof(reply));
}

/* Core X11 predefined atoms exist independently of clients and dynamic slots. */
static const char* const g_predefined_atoms[] = {
    "PRIMARY", "SECONDARY", "ARC", "ATOM", "BITMAP", "CARDINAL", "COLORMAP",
    "CURSOR", "CUT_BUFFER0", "CUT_BUFFER1", "CUT_BUFFER2", "CUT_BUFFER3",
    "CUT_BUFFER4", "CUT_BUFFER5", "CUT_BUFFER6", "CUT_BUFFER7", "DRAWABLE",
    "FONT", "INTEGER", "PIXMAP", "POINT", "RECTANGLE", "RESOURCE_MANAGER",
    "RGB_COLOR_MAP", "RGB_BEST_MAP", "RGB_BLUE_MAP", "RGB_DEFAULT_MAP",
    "RGB_GRAY_MAP", "RGB_GREEN_MAP", "RGB_RED_MAP", "STRING", "VISUALID",
    "WINDOW", "WM_COMMAND", "WM_HINTS", "WM_CLIENT_MACHINE", "WM_ICON_NAME",
    "WM_ICON_SIZE", "WM_NAME", "WM_NORMAL_HINTS", "WM_SIZE_HINTS", "WM_ZOOM_HINTS",
    "MIN_SPACE", "NORM_SPACE", "MAX_SPACE", "END_SPACE", "SUPERSCRIPT_X",
    "SUPERSCRIPT_Y", "SUBSCRIPT_X", "SUBSCRIPT_Y", "UNDERLINE_POSITION",
    "UNDERLINE_THICKNESS", "STRIKEOUT_ASCENT", "STRIKEOUT_DESCENT", "ITALIC_ANGLE",
    "X_HEIGHT", "QUAD_WIDTH", "WEIGHT", "POINT_SIZE", "RESOLUTION", "COPYRIGHT",
    "NOTICE", "FONT_NAME", "FAMILY_NAME", "FULL_NAME", "CAP_HEIGHT", "WM_CLASS",
    "WM_TRANSIENT_FOR"
};

static uint32_t predefined_atom_id(const char* name) {
    for (unsigned i = 0; i < sizeof(g_predefined_atoms) / sizeof(g_predefined_atoms[0]); i++)
        if (!strcmp(name, g_predefined_atoms[i])) return i + 1;
    return 0;
}

static void handle_query_extension(const uint8_t* req, int total, x11_client_t* cli) {
    if (total < 8 || total != 8 + ((rd16(req + 4) + 3) & ~3)) {
        request_error(cli, X11_OP_QUERY_EXTENSION, 16, 0); /* BadLength */
        return;
    }
    uint8_t reply[32] = {0};
    reply[0] = 1;
    x11_wr16(reply + 2, (uint16_t)cli->sequence);
    /* No extension opcodes are implemented. present/opcode/event/error = 0. */
    event_push(reply, sizeof(reply));
}

static void handle_get_atom_name(const uint8_t* req, int total, x11_client_t* cli) {
    if (total != 8) {
        request_error(cli, X11_OP_GET_ATOM_NAME, 16, 0);
        return;
    }
    uint32_t id = rd32(req + 4);
    const char* name = 0;
    if (id > 0 && id <= sizeof(g_predefined_atoms) / sizeof(g_predefined_atoms[0]))
        name = g_predefined_atoms[id - 1];
    else {
        for (int i = 0; i < X11_SERVER_MAX_ATOMS; i++) {
            if (g_atoms[i].in_use && g_atoms[i].id == id) {
                name = g_atoms[i].name;
                break;
            }
        }
    }
    if (!name) {
        request_error(cli, X11_OP_GET_ATOM_NAME, 5, id); /* BadAtom */
        return;
    }
    unsigned name_len = (unsigned)strlen(name);
    unsigned padded = (name_len + 3) & ~3U;
    uint8_t reply[32 + X11_ATOM_NAME_MAX] = {0};
    reply[0] = 1;
    x11_wr16(reply + 2, (uint16_t)cli->sequence);
    x11_wr32(reply + 4, padded / 4);
    x11_wr16(reply + 8, (uint16_t)name_len);
    memcpy(reply + 32, name, name_len);
    event_push(reply, 32 + (int)padded);
}

static void handle_get_window_attributes(const uint8_t* req, int total,
                                         x11_client_t* cli) {
    if (total != 8) {
        request_error(cli, X11_OP_GET_WINDOW_ATTRS, 16, 0);
        return;
    }
    uint32_t id = rd32(req + 4);
    if (!win_find(id)) {
        request_error(cli, X11_OP_GET_WINDOW_ATTRS, 3, id); /* BadWindow */
        return;
    }
    /* The current window model only retains geometry and mapping state.
       It cannot truthfully report visual/class/colormap/event selections.
       Return BadImplementation rather than inventing attributes or hanging. */
    request_error(cli, X11_OP_GET_WINDOW_ATTRS, 17, 0);
}

// ---- 请求解码 ----

static void handle_create_window(const uint8_t* req, int total) {
    (void)total;
    uint32_t id = rd32(req + 4);
    uint32_t parent = rd32(req + 8);
    int x = (int16_t)rd16(req + 12);
    int y = (int16_t)rd16(req + 14);
    int w = rd16(req + 16);
    int h = rd16(req + 18);
    x11_window_t* win = win_alloc(id);
    if (win) { win->parent = parent; win->x = x; win->y = y; win->w = w; win->h = h; }
}

static void handle_destroy_window(const uint8_t* req) {
    uint32_t id = rd32(req + 4);
    x11_window_t* win = win_find(id);
    if (win) win->in_use = 0;
}

static void handle_map_window(const uint8_t* req, x11_client_t* cli) {
    uint32_t id = rd32(req + 4);
    x11_window_t* win = win_find(id);
    if (win) {
        win->mapped = 1;
        int idx = (int)(cli - g_clients);
        x11_server_emit_map_notify(idx, id);
        if (idx >= 0 && idx < X11_SERVER_MAX_CLIENTS && !g_clients[idx].first_window)
            g_clients[idx].first_window = 1;
    }
}

static void handle_unmap_window(const uint8_t* req) {
    uint32_t id = rd32(req + 4);
    x11_window_t* win = win_find(id);
    if (win) win->mapped = 0;
}

static void handle_configure_window(const uint8_t* req, int total) {
    uint32_t id = rd32(req + 4);
    x11_window_t* win = win_find(id);
    if (!win) return;
    uint16_t mask = rd16(req + 8);
    const uint8_t* vals = req + 12;
    int vi = 0;
    if (mask & 0x0001) { win->x = (int16_t)rd16(vals + vi*4); vi++; }
    if (mask & 0x0002) { win->y = (int16_t)rd16(vals + vi*4); vi++; }
    if (mask & 0x0004) { win->w = rd16(vals + vi*4); vi++; }
    if (mask & 0x0008) { win->h = rd16(vals + vi*4); vi++; }
    (void)total;
}

static void handle_intern_atom(const uint8_t* req, int total, x11_client_t* cli) {
    (void)total;
    uint16_t name_len = rd16(req + 4);
    const char* name = (const char*)(req + 8);
    char buf[X11_ATOM_NAME_MAX];
    int copy_len = name_len < X11_ATOM_NAME_MAX - 1 ? name_len : X11_ATOM_NAME_MAX - 1;
    memcpy(buf, name, copy_len);
    buf[copy_len] = 0;
    uint32_t id = predefined_atom_id(buf);
    x11_atom_t* atom = 0;
    if (!id) {
        atom = atom_find_by_name(buf);
        if (!atom) atom = atom_alloc(buf);
        if (atom) id = atom->id;
    }
    // 回复: type(1)=1 + pad(1) + seq(2) + reply_len(4)=0 + atom(4) + pad(20)
    uint8_t reply[32] = {0};
    reply[0] = 1;
    reply[2] = (uint8_t)(cli->sequence & 0xFF);
    reply[3] = (uint8_t)((cli->sequence >> 8) & 0xFF);
    if (id) {
        reply[8]  = (uint8_t)(id & 0xFF);
        reply[9]  = (uint8_t)((id >> 8) & 0xFF);
        reply[10] = (uint8_t)((id >> 16) & 0xFF);
        reply[11] = (uint8_t)((id >> 24) & 0xFF);
    }
    event_push(reply, 32);
}

// T2.3: GetGeometry(14) → 窗口根/几何回复 (Chrome 启动期必需)
static void handle_get_geometry(const uint8_t* req, x11_client_t* cli) {
    uint32_t drawable = rd32(req + 4);
    uint8_t reply[32] = {0};
    reply[0] = 1;                                   // Reply
    reply[1] = 24;                                  // depth (root)
    reply[2] = (uint8_t)(cli->sequence & 0xFF);
    reply[3] = (uint8_t)((cli->sequence >> 8) & 0xFF);
    // length(4..7) = 0
    x11_window_t* win = win_find(drawable);
    uint32_t root = win ? win->parent : 0;
    int gx = 0, gy = 0, gw = 0, gh = 0, border = 0;
    if (win) { gx = win->x; gy = win->y; gw = win->w; gh = win->h; }
    reply[8]  = (uint8_t)(root & 0xFF);
    reply[9]  = (uint8_t)((root >> 8) & 0xFF);
    reply[10] = (uint8_t)((root >> 16) & 0xFF);
    reply[11] = (uint8_t)((root >> 24) & 0xFF);
    reply[12] = (uint8_t)(gx & 0xFF); reply[13] = (uint8_t)((gx >> 8) & 0xFF);
    reply[14] = (uint8_t)(gy & 0xFF); reply[15] = (uint8_t)((gy >> 8) & 0xFF);
    reply[16] = (uint8_t)(gw & 0xFF); reply[17] = (uint8_t)((gw >> 8) & 0xFF);
    reply[18] = (uint8_t)(gh & 0xFF); reply[19] = (uint8_t)((gh >> 8) & 0xFF);
    reply[20] = (uint8_t)(border & 0xFF); reply[21] = (uint8_t)((border >> 8) & 0xFF);
    event_push(reply, 32);
}

// T2.3: GetProperty(20) → 最小空回复 (避免 Chrome 阻塞)
static void handle_get_property(const uint8_t* req, x11_client_t* cli) {
    (void)req;
    uint8_t reply[32] = {0};
    reply[0] = 1;                                   // Reply
    reply[1] = 0;                                   // format = 0 (无数据)
    reply[2] = (uint8_t)(cli->sequence & 0xFF);
    reply[3] = (uint8_t)((cli->sequence >> 8) & 0xFF);
    // length=0, type=None(0), bytes_after=0, value_len=0
    event_push(reply, 32);
}

static void handle_create_gc(const uint8_t* req, int total) {
    (void)total;
    uint32_t id = rd32(req + 4);
    gc_alloc(id);
}

static void handle_free_gc(const uint8_t* req) {
    uint32_t id = rd32(req + 4);
    x11_gc_t* gc = gc_find(id);
    if (gc) gc->in_use = 0;
}

static void handle_create_pixmap(const uint8_t* req) {
    uint32_t id = rd32(req + 4);
    int depth = req[12];
    int w = rd16(req + 14);
    int h = rd16(req + 16);
    x11_pixmap_t* px = px_alloc(id);
    if (px) { px->depth = depth; px->w = w; px->h = h; }
}

static void handle_free_pixmap(const uint8_t* req) {
    uint32_t id = rd32(req + 4);
    x11_pixmap_t* px = px_find(id);
    if (px) px->in_use = 0;
}

static void handle_put_image(const uint8_t* req, int total, x11_client_t* cli) {
    uint32_t drawable = rd32(req + 8);
    int depth = req[16];
    int w = rd16(req + 18);
    int h = rd16(req + 20);
    int dst_x = (int16_t)rd16(req + 22);
    int dst_y = (int16_t)rd16(req + 24);
    (void)drawable; (void)depth;
    int pixel_count = w * h;
    int max_pixels = (int)sizeof(g_putimage_buf) / 4;
    if (pixel_count > max_pixels) pixel_count = max_pixels;
    const uint8_t* img_data = req + 28;
    int data_avail = total - 28;
    int copy_bytes = data_avail < pixel_count * 4 ? data_avail : pixel_count * 4;
    if (copy_bytes < 0) copy_bytes = 0;
    memcpy(g_putimage_buf, img_data, copy_bytes);
    if (copy_bytes < (int)sizeof(g_putimage_buf))
        memset(g_putimage_buf + copy_bytes, 0, sizeof(g_putimage_buf) - copy_bytes);
    g_putimage_x = dst_x; g_putimage_y = dst_y;
    g_putimage_w = w; g_putimage_h = h;
    g_putimage_valid = 1;
    x11_server_mark_dirty(dst_x, dst_y, dst_x + w - 1, dst_y + h - 1);
    // T2.1 兜底: 直绘根窗口且从未 MapWindow 时, 以首个 PutImage 作为首窗信号
    {
        int idx = (int)(cli - g_clients);
        if (idx >= 0 && idx < X11_SERVER_MAX_CLIENTS && !g_clients[idx].first_window)
            g_clients[idx].first_window = 1;
    }
    // 桥接到 gfx_pixel_rgb (BGRX -> RGB)
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            int idx = (row * w + col) * 4;
            if (idx + 2 < copy_bytes) {
                uint8_t b = img_data[idx + 0];
                uint8_t g = img_data[idx + 1];
                uint8_t r = img_data[idx + 2];
                gfx_pixel_rgb(dst_x + col, dst_y + row, r, g, b);
            }
        }
    }
}

static void handle_copy_area(const uint8_t* req) {
    int dst_x = (int16_t)rd16(req + 20);
    int dst_y = (int16_t)rd16(req + 22);
    int w = rd16(req + 24);
    int h = rd16(req + 26);
    x11_server_mark_dirty(dst_x, dst_y, dst_x + w - 1, dst_y + h - 1);
}

static void handle_clear_area(const uint8_t* req) {
    int x = (int16_t)rd16(req + 8);
    int y = (int16_t)rd16(req + 10);
    int w = rd16(req + 12);
    int h = rd16(req + 14);
    x11_server_mark_dirty(x, y, x + w - 1, y + h - 1);
}

static void handle_poly_fill_rect(const uint8_t* req, int total) {
    uint32_t gc_id = rd32(req + 8);
    uint32_t fg = 0;
    x11_gc_t* gc = gc_find(gc_id);
    if (gc) fg = gc->foreground;
    uint8_t r = (uint8_t)((fg >> 16) & 0xFF);
    uint8_t g = (uint8_t)((fg >> 8) & 0xFF);
    uint8_t b = (uint8_t)(fg & 0xFF);
    int rect_start = 12;
    int rect_count = (total - rect_start) / 8;
    for (int i = 0; i < rect_count; i++) {
        const uint8_t* rd = req + rect_start + i * 8;
        int x = (int16_t)rd16(rd);
        int y = (int16_t)rd16(rd + 2);
        int w = rd16(rd + 4);
        int h = rd16(rd + 6);
        gfx_fill_rgb(x, y, x + w - 1, y + h - 1, r, g, b);
        x11_server_mark_dirty(x, y, x + w - 1, y + h - 1);
    }
}

static int decode_request(x11_client_t* cli, const uint8_t* req, int total) {
    uint8_t op = req[0];
    cli->sequence++;
    switch (op) {
        case X11_OP_CREATE_WINDOW:    handle_create_window(req, total); break;
        case X11_OP_DESTROY_WINDOW:   handle_destroy_window(req); break;
        case X11_OP_MAP_WINDOW:       handle_map_window(req, cli); break;
        case X11_OP_UNMAP_WINDOW:     handle_unmap_window(req); break;
        case X11_OP_CONFIGURE_WINDOW: handle_configure_window(req, total); break;
        case X11_OP_INTERN_ATOM:      handle_intern_atom(req, total, cli); break;
        case X11_OP_CREATE_GC:        handle_create_gc(req, total); break;
        case X11_OP_FREE_GC:          handle_free_gc(req); break;
        case X11_OP_CREATE_PIXMAP:    handle_create_pixmap(req); break;
        case X11_OP_FREE_PIXMAP:      handle_free_pixmap(req); break;
        case X11_OP_PUT_IMAGE:        handle_put_image(req, total, cli); break;
        case X11_OP_COPY_AREA:        handle_copy_area(req); break;
        case X11_OP_CLEAR_AREA:       handle_clear_area(req); break;
        case X11_OP_POLY_FILL_RECT:   handle_poly_fill_rect(req, total); break;
        case X11_OP_GET_GEOMETRY:     handle_get_geometry(req, cli); break;
        case X11_OP_GET_PROPERTY:     handle_get_property(req, cli); break;
        case X11_OP_QUERY_EXTENSION:  handle_query_extension(req, total, cli); break;
        case X11_OP_GET_ATOM_NAME:    handle_get_atom_name(req, total, cli); break;
        case X11_OP_GET_WINDOW_ATTRS: handle_get_window_attributes(req, total, cli); break;
        case X11_OP_CHANGE_WINDOW_ATTRS:
        case X11_OP_QUERY_TREE:
        case X11_OP_CHANGE_PROPERTY:
        case X11_OP_OPEN_FONT:
        case X11_OP_CLOSE_FONT:
        case X11_OP_LIST_FONTS:
        case X11_OP_CHANGE_GC:
        case X11_OP_GET_IMAGE:
        case X11_OP_LIST_EXTENSIONS:
            break; // 已知但简化跳过
        default:
            syslog(SYSLOG_DEBUG, "[x11] 未实现请求 opcode=%d pid=%d", op, cli - g_clients);
            break;
    }
    return total;
}

// ---- 公开接口 ----

void x11_server_init(void) {
    x11_server_reset();
}

void x11_server_reset(void) {
    memset(g_clients, 0, sizeof(g_clients));
    memset(g_windows, 0, sizeof(g_windows));
    memset(g_gcs, 0, sizeof(g_gcs));
    memset(g_pixmaps, 0, sizeof(g_pixmaps));
    memset(g_atoms, 0, sizeof(g_atoms));
    memset(g_focus, 0, sizeof(g_focus));
    g_event_len = 0;
    g_dirty_valid = 0;
    g_putimage_valid = 0;
    x11_resource_reset();
}

// ---- T2.1: 首窗检测与事件回送 ----

void x11_server_on_client_connect(int client_idx) {
    if (client_idx < 0 || client_idx >= X11_SERVER_MAX_CLIENTS) return;
    x11_client_t* cli = &g_clients[client_idx];
    cli->in_use = 1;
    cli->setup_done = 0;
    cli->sequence = 0;
    cli->recv_len = 0;
    cli->first_window = 0;
    g_focus[client_idx].in_use = 0;
    g_focus[client_idx].focus_window = 0;
}

void x11_server_emit_map_notify(int client_idx, uint32_t window_id) {
    uint8_t evt[32] = {0};
    evt[0] = X11_EV_MAP_NOTIFY;               // 19
    if (client_idx >= 0 && client_idx < X11_SERVER_MAX_CLIENTS) {
        uint16_t seq = (uint16_t)(g_clients[client_idx].sequence & 0xFFFF);
        evt[2] = (uint8_t)(seq & 0xFF);
        evt[3] = (uint8_t)((seq >> 8) & 0xFF);
    }
    evt[4] = (uint8_t)(window_id & 0xFF);
    evt[5] = (uint8_t)((window_id >> 8) & 0xFF);
    evt[6] = (uint8_t)((window_id >> 16) & 0xFF);
    evt[7] = (uint8_t)((window_id >> 24) & 0xFF);
    evt[8] = evt[4]; evt[9] = evt[5]; evt[10] = evt[6]; evt[11] = evt[7];
    event_push(evt, 32);
}

void x11_server_emit_expose(int client_idx, uint32_t window_id,
                            int x, int y, int w, int h) {
    uint8_t evt[32] = {0};
    evt[0] = X11_EV_EXPOSE;                   // 12
    if (client_idx >= 0 && client_idx < X11_SERVER_MAX_CLIENTS) {
        uint16_t seq = (uint16_t)(g_clients[client_idx].sequence & 0xFFFF);
        evt[2] = (uint8_t)(seq & 0xFF);
        evt[3] = (uint8_t)((seq >> 8) & 0xFF);
    }
    evt[4] = (uint8_t)(window_id & 0xFF);
    evt[5] = (uint8_t)((window_id >> 8) & 0xFF);
    evt[6] = (uint8_t)((window_id >> 16) & 0xFF);
    evt[7] = (uint8_t)((window_id >> 24) & 0xFF);
    evt[8]  = (uint8_t)(x & 0xFF); evt[9]  = (uint8_t)((x >> 8) & 0xFF);
    evt[10] = (uint8_t)(y & 0xFF); evt[11] = (uint8_t)((y >> 8) & 0xFF);
    evt[12] = (uint8_t)(w & 0xFF); evt[13] = (uint8_t)((w >> 8) & 0xFF);
    evt[14] = (uint8_t)(h & 0xFF); evt[15] = (uint8_t)((h >> 8) & 0xFF);
    event_push(evt, 32);
}

int x11_server_first_window_flag(int client_idx) {
    if (client_idx < 0 || client_idx >= X11_SERVER_MAX_CLIENTS) return 0;
    return g_clients[client_idx].first_window;
}

int x11_server_on_data(int client_idx, const uint8_t* data, int len) {
    if (client_idx < 0 || client_idx >= X11_SERVER_MAX_CLIENTS) return -1;
    x11_client_t* cli = &g_clients[client_idx];
    cli->in_use = 1;
    int processed = 0;
    while (processed < len) {
        int avail = cli->recv_len + (len - processed);
        // 先确保 recv_buf 有足够数据
        if (cli->recv_len > 0) {
            int copy = len - processed;
            if (cli->recv_len + copy > X11_SERVER_RECV_BUF)
                copy = X11_SERVER_RECV_BUF - cli->recv_len;
            memcpy(cli->recv_buf + cli->recv_len, data + processed, copy);
            cli->recv_len += copy;
            processed += copy;
            avail = cli->recv_len;
        }
        const uint8_t* buf = cli->recv_len > 0 ? cli->recv_buf : data + processed;
        int buf_len = cli->recv_len > 0 ? cli->recv_len : (len - processed);
        if (buf_len < 4) break;
        uint16_t req_len = rd16(buf + 2);
        if (req_len == 0) break;
        int total = req_len * 4;
        if (buf_len < total) break;
        decode_request(cli, buf, total);
        if (cli->recv_len > 0) {
            int remaining = cli->recv_len - total;
            if (remaining > 0) memmove(cli->recv_buf, cli->recv_buf + total, remaining);
            cli->recv_len = remaining;
        } else {
            processed += total;
        }
    }
    return processed;
}

void x11_server_inject_key(int keycode, int pressed) {
    uint8_t evt[32] = {0};
    evt[0] = (uint8_t)(pressed ? X11_EV_KEY_PRESS : X11_EV_KEY_RELEASE);
    evt[1] = (uint8_t)keycode;
    event_push(evt, 32);
}

void x11_server_inject_mouse(int x, int y, int button, int pressed) {
    uint8_t evt[32] = {0};
    if (button > 0) {
        evt[0] = (uint8_t)(pressed ? X11_EV_BUTTON_PRESS : X11_EV_BUTTON_RELEASE);
        evt[1] = (uint8_t)button;
    } else {
        evt[0] = X11_EV_MOTION_NOTIFY;
    }
    evt[16] = (uint8_t)(x & 0xFF); evt[17] = (uint8_t)((x >> 8) & 0xFF);
    evt[18] = (uint8_t)(y & 0xFF); evt[19] = (uint8_t)((y >> 8) & 0xFF);
    event_push(evt, 32);
}

// ---- T2.2: 焦点表与滚轮注入 ----

void x11_server_inject_scroll(int x, int y, int button) {
    // 滚轮: button 4=上滚 / 5=下滚, 各产生 ButtonPress + ButtonRelease
    uint8_t press[32] = {0};
    press[0] = X11_EV_BUTTON_PRESS;
    press[1] = (uint8_t)button;
    press[16] = (uint8_t)(x & 0xFF); press[17] = (uint8_t)((x >> 8) & 0xFF);
    press[18] = (uint8_t)(y & 0xFF); press[19] = (uint8_t)((y >> 8) & 0xFF);
    event_push(press, 32);
    uint8_t release[32] = {0};
    release[0] = X11_EV_BUTTON_RELEASE;
    release[1] = (uint8_t)button;
    release[16] = press[16]; release[17] = press[17];
    release[18] = press[18]; release[19] = press[19];
    event_push(release, 32);
}

void x11_server_set_focus(int client_idx, uint32_t window_id) {
    if (client_idx < 0 || client_idx >= X11_SERVER_MAX_CLIENTS) return;
    g_focus[client_idx].in_use = 1;
    g_focus[client_idx].focus_window = window_id;
}

int x11_server_get_focus(int client_idx, uint32_t* out_window) {
    if (client_idx < 0 || client_idx >= X11_SERVER_MAX_CLIENTS) return 0;
    if (!g_focus[client_idx].in_use) return 0;
    if (out_window) *out_window = g_focus[client_idx].focus_window;
    return 1;
}

int x11_server_poll_event(uint8_t* out, int cap) {
    if (g_event_len == 0) return 0;
    int n = g_event_len < cap ? g_event_len : cap;
    memcpy(out, g_event_buf, n);
    if (g_event_len > n) memmove(g_event_buf, g_event_buf + n, g_event_len - n);
    g_event_len -= n;
    return n;
}

int x11_server_get_dirty_rect(int* x0, int* y0, int* x1, int* y1) {
    if (!g_dirty_valid) return 0;
    if (x0) *x0 = g_dirty_x0;
    if (y0) *y0 = g_dirty_y0;
    if (x1) *x1 = g_dirty_x1;
    if (y1) *y1 = g_dirty_y1;
    return 1;
}

void x11_server_clear_dirty(void) { g_dirty_valid = 0; }

void x11_server_mark_dirty(int x0, int y0, int x1, int y1) {
    if (!g_dirty_valid) {
        g_dirty_x0 = x0; g_dirty_y0 = y0; g_dirty_x1 = x1; g_dirty_y1 = y1;
        g_dirty_valid = 1;
    } else {
        if (x0 < g_dirty_x0) g_dirty_x0 = x0;
        if (y0 < g_dirty_y0) g_dirty_y0 = y0;
        if (x1 > g_dirty_x1) g_dirty_x1 = x1;
        if (y1 > g_dirty_y1) g_dirty_y1 = y1;
    }
}

void x11_server_cleanup_client(int client_idx) {
    if (client_idx < 0 || client_idx >= X11_SERVER_MAX_CLIENTS) return;
    g_clients[client_idx].in_use = 0;
    g_clients[client_idx].recv_len = 0;
    g_clients[client_idx].setup_done = 0;
    g_focus[client_idx].in_use = 0;
    g_focus[client_idx].focus_window = 0;
}

uint32_t x11_server_intern_atom(const char* name) {
    if (!name) return 0;
    uint32_t predefined = predefined_atom_id(name);
    if (predefined) return predefined;
    x11_atom_t* atom = atom_find_by_name(name);
    if (!atom) atom = atom_alloc(name);
    return atom ? atom->id : 0;
}

int x11_server_window_mapped(uint32_t id) {
    x11_window_t* w = win_find(id);
    return w ? w->mapped : 0;
}

int x11_server_window_exists(uint32_t id) { return win_find(id) != 0; }
int x11_server_gc_exists(uint32_t id) { return gc_find(id) != 0; }
int x11_server_pixmap_exists(uint32_t id) { return px_find(id) != 0; }

int x11_server_window_geometry(uint32_t id, int* x, int* y, int* w, int* h) {
    x11_window_t* win = win_find(id);
    if (!win) return 0;
    if (x) *x = win->x; if (y) *y = win->y;
    if (w) *w = win->w; if (h) *h = win->h;
    return 1;
}

int x11_server_gc_colors(uint32_t id, uint32_t* fg, uint32_t* bg) {
    x11_gc_t* gc = gc_find(id);
    if (!gc) return 0;
    if (fg) *fg = gc->foreground; if (bg) *bg = gc->background;
    return 1;
}

void x11_server_gc_set_colors(uint32_t id, uint32_t fg, uint32_t bg) {
    x11_gc_t* gc = gc_find(id);
    if (gc) { gc->foreground = fg; gc->background = bg; }
}

int x11_server_get_putimage(uint32_t* out_x, uint32_t* out_y,
                            uint32_t* out_w, uint32_t* out_h,
                            uint8_t* out_buf, int buf_cap) {
    if (!g_putimage_valid) return 0;
    if (out_x) *out_x = g_putimage_x;
    if (out_y) *out_y = g_putimage_y;
    if (out_w) *out_w = g_putimage_w;
    if (out_h) *out_h = g_putimage_h;
    if (out_buf) {
        int copy = (int)sizeof(g_putimage_buf);
        if (copy > buf_cap) copy = buf_cap;
        memcpy(out_buf, g_putimage_buf, copy);
    }
    return 1;
}

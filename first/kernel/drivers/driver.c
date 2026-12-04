// driver.c - 统一系统驱动管理
// 内置驱动在 drv_init_all() 中注册并自动初始化; 任一驱动失败只标记状态,
// 不中断后续启动, 保证"一个驱动坏了不影响整体"。
#include "driver.h"
#include "vga.h"
#include "kb.h"
#include "mouse.h"
#include "ata.h"
#include "idt.h"     // idt_init / pic_init / pit_init
#include "serial.h"
#include "io.h"

// 本地调试输出: 直接写 COM1 (0x3F8), 等待 THRE。用于在 VMware 下定位崩溃驱动。
static void dbg_serial(const char* s) {
#ifdef DRV_HOST_TEST
    (void)s;
#else
    while (*s) {
        serial_debug_putc(*s++);
    }
#endif
}

static driver_t g_drv[DRV_MAX];
static int      g_ndrv = 0;

const char* drv_type_str(drv_type_t t) {
    switch (t) {
        case DRV_DISPLAY: return "display";
        case DRV_INPUT:   return "input";
        case DRV_BLOCK:    return "block";
        case DRV_CHAR:     return "char";
        case DRV_BUS:      return "bus";
        case DRV_MISC:     return "misc";
        case DRV_NET:      return "net";
        default:           return "?";
    }
}

const char* drv_status_str(int s) {
    if (s > 0) return "active";
    if (s < 0) return "failed";
    return "unloaded";
}

// ---- 内置驱动初始化包装 (把各模块的 void init 包成 int(*)(void)) ----
static int d_vga(void)    { vga_init(); return 0; }
static int d_kb(void)     { kb_init();  return 0; }
static int d_mouse(void)  { mouse_init(); return 0; }
static int d_ata(void)    { return ata_probe(); }   // 探测到设备即激活
static int d_serial(void) { return 0; }             // 已在 kernel_main 最早初始化
static int d_idt(void)    { idt_init(); return 0; }
static int d_pic(void)    { pic_init();  return 0; }
static int d_pit(void)    { pit_init(1000); return 0; }
// LAPIC: 默认只探测, 周期定时器由 arch_timer 的 timer_use_lapic() 显式切换,
// 避免与 PIT 双源 tick (KR9)。lapic_init 已在 timer_init() 中调用, 这里幂等。
extern int lapic_init(void);
static int d_lapic(void)  { return lapic_init(); }
// 网卡 (e1000, PCI): 需在 pic/idt 之后 (PCI 配置空间本身不依赖中断, 纯轮询)
extern int net_e1000_init(void);
static int d_e1000(void)  { return net_e1000_init(); }
#ifdef DRV_TEST_FAIL
static int d_test_fail(void) { return -5; }
#endif

static int drv_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static void add_builtin(const char* name, drv_type_t type,
                        int (*init)(void), const char* desc) {
    if (g_ndrv >= DRV_MAX) return;
    driver_t* d = &g_drv[g_ndrv++];
    d->name = name;
    d->type = type;
    d->init = init;
    d->desc = desc;
    d->status = 0;
    d->builtin = 1;
    d->state = DRV_STATE_UNKNOWN; d->stage = 0; d->err = 0; d->init_ms = 0;
}


static void dbg_int(int v) {
    char buf[12]; int n = 0;
    if (v == 0) buf[n++] = '0';
    if (v < 0) { dbg_serial("-"); v = -v; }
    while (v > 0) { buf[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) { char c[2]; c[0] = buf[--n]; c[1] = 0; dbg_serial(c); }
}

const char* drv_state_str(drv_state_t s) {
    switch (s) {
    case DRV_STATE_READY:   return "ready";
    case DRV_STATE_TIMEOUT: return "timeout";
    case DRV_STATE_FAILED:  return "failed";
    case DRV_STATE_SKIPPED: return "skipped";
    default:                return "unknown";
    }
}

static void drv_apply_result(driver_t* d, int rc, uint32_t t0, uint32_t t1, int stage) {
    d->stage = (uint8_t)stage;
    d->init_ms = t1 - t0;
    if (rc == 0) { d->status = 1; d->state = DRV_STATE_READY; d->err = 0; }
    else { d->status = -1; d->state = DRV_STATE_FAILED; d->err = (int16_t)rc; }
    dbg_serial("\r\n[drv] name="); dbg_serial(d->name);
    dbg_serial(" state="); dbg_serial(drv_state_str((drv_state_t)d->state));
    dbg_serial(" err="); dbg_int((int)d->err); dbg_serial("\r\n");
}

void drv_init_all(void) {
    g_ndrv = 0;
    // 注意: CPU 异常/中断控制器 (idt/pic/pit) 必须在所有会注册 IRQ 或可能触发
    // 异常的硬件驱动 (vga/kb/mouse/ata/serial) 之前初始化。否则这些驱动里一旦
    // 访问尚未初始化的 PIC 端口或发生异常, 因无 IDT 处理而 triple fault -> 重启循环。
    add_builtin("idt",    DRV_BUS,     d_idt,    "IDT / exception handlers");
    add_builtin("pic",    DRV_BUS,     d_pic,    "8259A PIC");
    add_builtin("pit",    DRV_MISC,    d_pit,    "PIT timer (1000 Hz)");
    add_builtin("lapic",  DRV_BUS,     d_lapic,  "Local APIC probe (periodic timer opt-in)");
    add_builtin("vga",    DRV_DISPLAY, d_vga,    "VGA text/mode13h display");
    add_builtin("kb",     DRV_INPUT,   d_kb,     "PS/2 keyboard (scancode set 1)");
    add_builtin("mouse",  DRV_INPUT,   d_mouse,  "PS/2 mouse");
    add_builtin("ata",    DRV_BLOCK,   d_ata,    "ATA PIO LBA28 block device");
    add_builtin("serial", DRV_CHAR,    d_serial, "COM1 serial console (debug)");
    add_builtin("e1000",  DRV_NET,     d_e1000,  "Intel e1000 NIC (PCI, polled)");
#ifdef DRV_TEST_FAIL
    add_builtin("testfail", DRV_MISC, d_test_fail, "K0-G8 injected failure");
#endif

    // 自动初始化全部内置驱动: 逐驱动计时 + 四态映射; 单个失败不阻断后续。
    for (int i = 0; i < g_ndrv; i++) {
        driver_t* d = &g_drv[i];
        dbg_serial("[drv] init: "); dbg_serial(d->name); dbg_serial(" ...\r\n");
        uint32_t t0 = get_ticks();
        int rc = d->init ? d->init() : -1;
        uint32_t t1 = get_ticks();
        drv_apply_result(d, rc, t0, t1, i + 1);
    }
}

int drv_register(const char* name, drv_type_t type,
                 int (*init)(void), const char* desc) {
    if (drv_find(name)) return -1;        // 同名拒绝
    if (g_ndrv >= DRV_MAX) return -1;
    driver_t* d = &g_drv[g_ndrv++];
    d->name = name;
    d->type = type;
    d->init = init;
    d->desc = desc;
    d->status = 0;
    d->builtin = 0;
    d->state = DRV_STATE_UNKNOWN; d->stage = 0; d->err = 0; d->init_ms = 0;
    return 0;
}

int drv_load(const char* name) {
    driver_t* d = drv_find(name);
    if (!d) return 0;
    uint32_t t0 = get_ticks();
    int r = d->init ? d->init() : -1;
    uint32_t t1 = get_ticks();
    drv_apply_result(d, r, t0, t1, d->stage ? d->stage : 0);
    return d->status;
}

int        drv_count(void)      { return g_ndrv; }
driver_t*  drv_get(int i)       { return (i >= 0 && i < g_ndrv) ? &g_drv[i] : 0; }
driver_t*  drv_find(const char* name) {
    for (int i = 0; i < g_ndrv; i++)
        if (g_drv[i].name && name && drv_strcmp(g_drv[i].name, name) == 0)
            return &g_drv[i];
    return 0;
}

drv_state_t drv_state(const char* name) {
    driver_t* d = drv_find(name);
    return d ? (drv_state_t)d->state : DRV_STATE_UNKNOWN;
}

int drv_last_error(const char* name) {
    driver_t* d = drv_find(name);
    return d ? (int)d->err : 0;
}

void drv_diag(drv_diag_fn cb, void* arg) {
    if (!cb) return;
    for (int i = 0; i < g_ndrv; i++) cb(&g_drv[i], arg);
}

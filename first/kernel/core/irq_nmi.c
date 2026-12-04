// irq_nmi.c - K2-T4 NMI: 栈上快照 + 首次继续 + 超阈值升级 panic。
//
// NMI 上下文禁止 kmalloc：现场只写静态快照与栈上缓冲。
#include "irq_nmi.h"
#include "serial.h"
#include "syslog.h"

#define NMI_LOG_TAIL 8

static nmi_frame_t g_last;
static int g_count;
static int g_threshold = 3;

void nmi_note(const nmi_frame_t* frame) {
    g_count++;
    if (!frame) return;
    g_last = *frame;
    serial_debug_puts("\r\n[nmi] count=");
    serial_debug_puts(g_count == 1 ? "1" : "+");
    serial_debug_puts(" rip=0x");
    for (int i = 60; i >= 0; i -= 4)
        serial_debug_putc("0123456789ABCDEF"[(frame->rip >> i) & 0xF]);
    serial_debug_puts(" cs=0x");
    for (int i = 28; i >= 0; i -= 4)
        serial_debug_putc("0123456789ABCDEF"[(frame->cs >> i) & 0xF]);
    serial_debug_puts(" rsp=0x");
    for (int i = 60; i >= 0; i -= 4)
        serial_debug_putc("0123456789ABCDEF"[(frame->rsp >> i) & 0xF]);
    serial_debug_puts("\r\n");

    int total = syslog_count();
    int first = total > NMI_LOG_TAIL ? total - NMI_LOG_TAIL : 0;
    for (int i = first; i < total; i++) {
        int level = 0;
        char line[64];
        if (syslog_read(i, &level, line, sizeof line) >= 0) {
            serial_debug_puts("[nmi] log ");
            serial_debug_puts(line);
            serial_debug_puts("\r\n");
        }
    }
}

int nmi_count(void) { return g_count; }

int nmi_set_threshold(int n) {
    if (n <= 0) return -22;   /* -EINVAL */
    g_threshold = n;
    return 0;
}

int nmi_threshold(void) { return g_threshold; }
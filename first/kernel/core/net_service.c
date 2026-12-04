// Bounded network commands for native ring3 apps. User buffers are copied
// while interrupts are masked, never passed into a potentially blocking driver.
#include "net_service.h"
#include "net.h"
#include "uaccess.h"
#include "paging.h"
#include "cpu.h"

static int g_net_service_busy;
static char g_net_service_output[NET_SERVICE_OUTPUT_MAX];

static int writable_user_buffer(void* p, uint64_t n) {
    if (!uaccess_ok(p, (unsigned long)n)) return 0;
    uint64_t end = (uint64_t)(uintptr_t)p + n;
    for (uint64_t v = (uint64_t)(uintptr_t)p & ~0xFFFULL; v < end; v += 0x1000) {
        uint64_t flags = 0;
        if (paging_query(v, &flags) < 0 ||
            (flags & (PG_PRESENT | PG_USER | PG_RW)) != (PG_PRESENT | PG_USER | PG_RW)) return 0;
    }
    return 1;
}

static int message(char* dst, int cap, const char* src) {
    int n = 0;
    while (src[n] && n + 1 < cap) { dst[n] = src[n]; n++; }
    dst[n] = 0;
    return n;
}

static int ping_message(char* dst, int cap, const uint8_t ip[4], int rtt) {
    char addr[16], number[12], text[80]; int n = 0, digits = 0;
    const char* prefix = "Reply from ";
    while (*prefix) text[n++] = *prefix++;
    net_ip_str(ip, addr);
    for (int i = 0; addr[i]; i++) text[n++] = addr[i];
    prefix = ": time="; while (*prefix) text[n++] = *prefix++;
    do { number[digits++] = (char)('0' + rtt % 10); rtt /= 10; } while (rtt);
    while (digits) text[n++] = number[--digits];
    text[n++] = ' '; text[n++] = 'm'; text[n++] = 's'; text[n++] = '\n'; text[n] = 0;
    return message(dst, cap, text);
}

int64_t net_service_call(uint64_t operation, const char* user_input,
                         void* user_output, uint64_t capacity) {
    // Check the 64-bit values before narrowing; malicious sizes cannot wrap.
    if (operation > NET_SERVICE_HTTP || !capacity || capacity > NET_SERVICE_OUTPUT_MAX) return -22;
    uint64_t saved_flags = irq_save();
    int64_t result = -14;
    char input[NET_SERVICE_INPUT_MAX]; input[0] = 0;
    if (!writable_user_buffer(user_output, capacity)) goto done;
    if (operation >= NET_SERVICE_DNS) {
        long length = strnlen_user(user_input, sizeof input);
        if (length < 0) goto done;
        if (!length) { result = -22; goto done; }
        if (copy_from_user(input, user_input, (unsigned long)length + 1)) goto done;
        // The network APIs accept a host or URL, never a command line.
        for (long i = 0; i < length; i++) {
            if ((unsigned char)input[i] <= 32 || (unsigned char)input[i] == 127) {
                result = -22; goto done;
            }
        }
    }
    if (g_net_service_busy) { result = -16; goto done; }
    g_net_service_busy = 1;
    int cap = (int)capacity;
    net_status_t status;
    net_get_status(&status);
    if (operation == NET_SERVICE_STATUS) {
        result = net_ifconfig(g_net_service_output, cap);
    } else if (!status.nic_present) {
        result = -19;
    } else if (operation == NET_SERVICE_UP || operation == NET_SERVICE_DOWN) {
        int enabled = operation == NET_SERVICE_UP;
        result = net_set_enabled(enabled);
        // An unplugged adapter may enable successfully but fail the immediate
        // DHCP attempt; report the actual switch state, not a false failure.
        net_get_status(&status);
        if (status.enabled == enabled)
            result = message(g_net_service_output, cap, enabled ?
                "Network enabled; use ifconfig to check address/link.\n" : "Network disabled.\n");
        else result = -5;
    } else if (!status.enabled || !status.link_up) {
        result = -100;
    } else if (operation == NET_SERVICE_DHCP) {
        result = net_dhcp_start() ? -5 : message(g_net_service_output, cap,
            "DHCP requested; use ifconfig to check the address.\n");
    } else if (!(status.ip[0] | status.ip[1] | status.ip[2] | status.ip[3])) {
        result = -99;
    } else {
        // Network polling/sleep uses timer interrupts. Keep the desktop alive
        // during bounded waits; the buffer is protected by the busy flag.
        irq_restore(saved_flags | 0x200ULL);
        uint8_t ip[4];
        if (operation == NET_SERVICE_HTTP) {
            int offset = 0;
            result = net_wget(input, g_net_service_output, cap, &offset, 0);
            if (result < 0) result = -5;
            // The current net_wget contract returns body bytes at offset zero.
            if (offset != 0) result = -5;
        } else if (net_dns_resolve(input, ip, 3000)) {
            result = -110;
        } else if (operation == NET_SERVICE_DNS) {
            char addr[16]; net_ip_str(ip, addr);
            result = message(g_net_service_output, cap, addr);
        } else {
            int rtt = net_ping(ip, 1500);
            result = rtt < 0 ? -110 : ping_message(g_net_service_output, cap, ip, rtt);
        }
        (void)irq_save();
    }
    // Recheck output permissions after waits and copy only initialized bytes.
    if (result > cap) result = -5;
    if (result >= 0 && (!writable_user_buffer(user_output, capacity) ||
        copy_to_user(user_output, g_net_service_output, (unsigned long)result))) result = -14;
    g_net_service_busy = 0;
done:
    irq_restore(saved_flags);
    return result;
}

#include "init_stage.h"

#include <stddef.h>
#include <stdint.h>

#include "serial.h"

extern uint32_t get_ticks(void);

static const char* const g_names[INIT_STAGE_COUNT] = {
    "heap", "gdt-syscall", "paging", "pmm",
    "drivers", "sched", "vfs", "config-syslog"
};

static uint32_t g_t0;
static uint8_t  g_degraded[INIT_STAGE_COUNT];
#ifdef INIT_STAGE_HOST_TEST
static int g_host_panics;
static int g_host_degrades;
#endif

static void stage_emit(const char* text) {
#ifdef INIT_STAGE_HOST_TEST
    extern void init_stage_host_emit(const char* text);
    init_stage_host_emit(text);
#else
    serial_debug_puts(text);
#endif
}

static void stage_emit_int(int value) {
    char buf[12];
    int n = 0;
    if (value < 0) { stage_emit("-"); value = -value; }
    if (value == 0) buf[n++] = '0';
    while (value > 0) { buf[n++] = (char)('0' + (value % 10)); value /= 10; }
    while (n > 0) { char c[2]; c[0] = buf[--n]; c[1] = 0; stage_emit(c); }
}

const char* init_stage_name(init_stage_t stage) {
    if ((unsigned)stage >= INIT_STAGE_COUNT) return "unknown";
    return g_names[stage];
}

int init_stage_is_core(init_stage_t stage) {
    return (unsigned)stage < INIT_STAGE_CONFIG_SYSLOG;
}

void init_stage_begin(init_stage_t stage) {
    g_t0 = get_ticks();
    stage_emit("\r\n[init] stage=");
    stage_emit(init_stage_name(stage));
    stage_emit(" begin\r\n");
}

void init_stage_end(init_stage_t stage) {
    uint32_t elapsed = get_ticks() - g_t0;
    stage_emit("\r\n[init] stage=");
    stage_emit(init_stage_name(stage));
    stage_emit(" status=ok elapsed_ms=");
    stage_emit_int((int)elapsed);
    stage_emit("\r\n");
}

int init_stage_fail(init_stage_t stage, int code, int required) {
    stage_emit("\r\n[init] stage=");
    stage_emit(init_stage_name(stage));
    stage_emit(" status=fail code=");
    stage_emit_int(code);
    stage_emit("\r\n");
    if (required) {
#ifdef INIT_STAGE_HOST_TEST
        g_host_panics++;
        return -1;
#else
        stage_emit("\r\n[init] REQUIRED STAGE FAILED: halt");
        for (;;) __asm__ volatile("cli; hlt");
#endif
    }
    if ((unsigned)stage < INIT_STAGE_COUNT && !g_degraded[stage]) {
        g_degraded[stage] = 1;
        stage_emit("\r\n[degrade] feature=");
        stage_emit(init_stage_name(stage));
        stage_emit(" reason=");
        stage_emit_int(code);
        stage_emit("\r\n");
#ifdef INIT_STAGE_HOST_TEST
        g_host_degrades++;
#endif
    }
    return 0;
}

#ifdef INIT_STAGE_HOST_TEST
int init_stage_host_panic_count(void) { return g_host_panics; }
int init_stage_host_degrade_count(void) { return g_host_degrades; }
#endif
#include "diag_syscall_stat.h"

#include <stddef.h>

typedef struct {
    uint16_t nr;
    uint16_t seen;
    uint32_t calls;
    uint32_t ok;
    uint32_t enosys;
} syscall_bucket_t;   /* 16B */

typedef struct {
    uint32_t calls;
    uint32_t ok;
    uint32_t enosys;
} syscall_overflow_t;

static syscall_bucket_t g_buckets[SYSCALL_BUCKET_COUNT];
static syscall_overflow_t g_overflow;
static uint8_t g_unimplemented[(SYSCALL_BUCKET_COUNT + 7) / 8];
static int g_unimplemented_total;

static int bit_test(const uint8_t* map, int index) {
    return (map[index / 8] >> (index % 8)) & 1;
}

static void bit_set(uint8_t* map, int index) {
    map[index / 8] |= (uint8_t)(1u << (index % 8));
}

void syscall_stat_note(uint32_t nr, int64_t ret) {
    if (nr >= SYSCALL_BUCKET_COUNT) {
        g_overflow.calls++;
        if (ret == SYSCALL_ENOSYS_VALUE) g_overflow.enosys++;
        else if (ret >= 0) g_overflow.ok++;
        return;
    }
    syscall_bucket_t* bucket = &g_buckets[nr];
    bucket->nr = (uint16_t)nr;
    bucket->seen = 1;
    bucket->calls++;
    if (ret == SYSCALL_ENOSYS_VALUE) {
        bucket->enosys++;
        if (!bit_test(g_unimplemented, (int)nr)) {
            bit_set(g_unimplemented, (int)nr);
            g_unimplemented_total++;
        }
    } else if (ret >= 0) {
        bucket->ok++;
    }
}

int syscall_unimplemented_count(void) { return g_unimplemented_total; }

int syscall_stat_overflow_calls(void) { return (int)g_overflow.calls; }

static int append(char* buf, int cap, int pos, const char* s) {
    while (*s && pos + 1 < cap) buf[pos++] = *s++;
    return pos;
}

static int append_uint(char* buf, int cap, int pos, uint32_t value) {
    char tmp[12];
    int n = 0;
    if (value == 0) tmp[n++] = '0';
    while (value) { tmp[n++] = (char)('0' + value % 10); value /= 10; }
    while (n > 0 && pos + 1 < cap) buf[pos++] = tmp[--n];
    return pos;
}

int syscall_stat_export(char* buf, int cap) {
    if (!buf || cap <= 0) return 0;
    int pos = 0;
    for (int i = 0; i < SYSCALL_BUCKET_COUNT; i++) {
        syscall_bucket_t* bucket = &g_buckets[i];
        if (!bucket->seen) continue;
        uint32_t err = bucket->calls - bucket->ok - bucket->enosys;
        pos = append(buf, cap, pos, "nr=");
        pos = append_uint(buf, cap, pos, (uint32_t)bucket->nr);
        pos = append(buf, cap, pos, " calls=");
        pos = append_uint(buf, cap, pos, bucket->calls);
        pos = append(buf, cap, pos, " ok=");
        pos = append_uint(buf, cap, pos, bucket->ok);
        pos = append(buf, cap, pos, " enosys=");
        pos = append_uint(buf, cap, pos, bucket->enosys);
        pos = append(buf, cap, pos, " err=");
        pos = append_uint(buf, cap, pos, err);
        pos = append(buf, cap, pos, "\n");
    }
    if (g_overflow.calls) {
        pos = append(buf, cap, pos, "nr=overflow calls=");
        pos = append_uint(buf, cap, pos, g_overflow.calls);
        pos = append(buf, cap, pos, " ok=");
        pos = append_uint(buf, cap, pos, g_overflow.ok);
        pos = append(buf, cap, pos, " enosys=");
        pos = append_uint(buf, cap, pos, g_overflow.enosys);
        pos = append(buf, cap, pos, " err=0\n");
    }
    pos = append(buf, cap, pos, "unimplemented=");
    pos = append_uint(buf, cap, pos, (uint32_t)g_unimplemented_total);
    pos = append(buf, cap, pos, "\nunimplemented_nrs=");
    int first = 1;
    for (int i = 0; i < SYSCALL_BUCKET_COUNT; i++) {
        if (!bit_test(g_unimplemented, i)) continue;
        if (!first) pos = append(buf, cap, pos, ",");
        pos = append_uint(buf, cap, pos, (uint32_t)i);
        first = 0;
    }
    pos = append(buf, cap, pos, "\n");
    buf[pos < cap ? pos : cap - 1] = 0;
    return pos;
}
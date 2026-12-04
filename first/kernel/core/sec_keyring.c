// sec_keyring.c - K3-T4 8 槽 × 32B 密钥槽。
//
// 主体判定与 sec_kptr 一致: owner_pid 相同, 或 pid==0 特权读取。
// 不引入新 syscall 编号; 仅内核内部/测试 API。
#include "sec_keyring.h"
#include "sched.h"
#include <string.h>

typedef struct {
    int      used;
    uint32_t len;
    int      owner_pid;
    uint8_t  bytes[KEY_MAX_BYTES];
} key_slot_t;

static key_slot_t g_keys[KEY_SLOTS];

static int slot_ok(int slot) {
    return slot >= 0 && slot < KEY_SLOTS;
}

static int allowed(const key_slot_t* key) {
    int pid = sched_current_pid();
    return pid == 0 || key->owner_pid == pid;
}

int key_put(int slot, const void* data, uint32_t len) {
    if (!slot_ok(slot)) return -22;              /* -EINVAL */
    if (!data || len == 0) return -22;
    if (len > KEY_MAX_BYTES) return -7;          /* -E2BIG */
    int pid = sched_current_pid();
    if (g_keys[slot].used && !allowed(&g_keys[slot])) return -1;  /* -EPERM */
    g_keys[slot].used = 1;
    g_keys[slot].len = len;
    g_keys[slot].owner_pid = pid;
    memset(g_keys[slot].bytes, 0, KEY_MAX_BYTES);
    const uint8_t* src = (const uint8_t*)data;
    for (uint32_t i = 0; i < len; i++) g_keys[slot].bytes[i] = src[i];
    return 0;
}

int key_read(int slot, void* out, uint32_t cap) {
    if (!slot_ok(slot)) return -22;
    if (!out || cap == 0) return -22;
    if (!g_keys[slot].used) return -2;           /* -ENOENT */
    if (!allowed(&g_keys[slot])) return -1;      /* -EPERM */
    uint32_t n = g_keys[slot].len < cap ? g_keys[slot].len : cap;
    uint8_t* dst = (uint8_t*)out;
    for (uint32_t i = 0; i < n; i++) dst[i] = g_keys[slot].bytes[i];
    return (int)g_keys[slot].len;
}

int key_destroy(int slot) {
    if (!slot_ok(slot)) return -22;
    if (!g_keys[slot].used) return -2;           /* -ENOENT */
    if (!allowed(&g_keys[slot])) return -1;      /* -EPERM */
    memset(g_keys[slot].bytes, 0, KEY_MAX_BYTES);
    g_keys[slot].len = 0;
    g_keys[slot].owner_pid = 0;
    g_keys[slot].used = 0;
    /* 显式校验清零 */
    for (int i = 0; i < KEY_MAX_BYTES; i++) {
        if (g_keys[slot].bytes[i] != 0) return -5;  /* -EIO */
    }
    return 0;
}
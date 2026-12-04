// devfs.c - /dev 字符设备实现 (B3-T3)
//
// 维护设备表 g_devices[], 每项含 read/write 回调。
// Random devices use CPU-provided random words; unavailable hardware fails closed.
#include "devfs.h"
#include "syslog.h"
#include <stddef.h>
#include <string.h>

static devfs_node_t g_devices[DEVFS_MAX_DEVICES];
static int          g_pts_used    = 0;

static int d_starts(const char* s, const char* p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

// ---- 随机数 ----

#define DEVFS_RNG_RDRAND 1
#define DEVFS_RNG_RDSEED 2
#define DEVFS_RNG_RETRIES 10

#ifdef DEVFS_RANDOM_TEST
/* Host tests inject hardware outcomes, never production entropy. */
extern unsigned devfs_test_rng_features(void);
extern int devfs_test_rng_word(unsigned source, uint64_t* value);
#define rng_features devfs_test_rng_features
#define rng_word devfs_test_rng_word
#else
static unsigned rng_features(void) {
#if defined(__x86_64__)
    uint32_t a, b, c, d, max_leaf;
    unsigned features = 0;
    __asm__ volatile("cpuid" : "=a"(max_leaf), "=b"(b), "=c"(c), "=d"(d)
                     : "a"(0), "c"(0));
    if (max_leaf >= 1) {
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                         : "a"(1), "c"(0));
        if (c & (1U << 30)) features |= DEVFS_RNG_RDRAND;
    }
    if (max_leaf >= 7) {
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                         : "a"(7), "c"(0));
        if (b & (1U << 18)) features |= DEVFS_RNG_RDSEED;
    }
    return features;
#else
    return 0;
#endif
}

static int rng_word(unsigned source, uint64_t* value) {
#if defined(__x86_64__)
    unsigned char ok;
    uint64_t word;
    if (source == DEVFS_RNG_RDRAND)
        __asm__ volatile("rdrand %0; setc %1" : "=r"(word), "=qm"(ok) : : "cc");
    else
        __asm__ volatile("rdseed %0; setc %1" : "=r"(word), "=qm"(ok) : : "cc");
    if (ok) *value = word;
    return ok != 0;
#else
    (void)source; (void)value;
    return 0;
#endif
}
#endif

static int rng_next(unsigned features, uint64_t* word) {
    for (int attempt = 0; attempt < DEVFS_RNG_RETRIES; attempt++) {
        if ((features & DEVFS_RNG_RDRAND) && rng_word(DEVFS_RNG_RDRAND, word)) return 1;
        if ((features & DEVFS_RNG_RDSEED) && rng_word(DEVFS_RNG_RDSEED, word)) return 1;
    }
    return 0;
}

int devfs_random_bytes(void* buf, int len) {
    if (len < 0) return -22;
    if (len == 0) return 0;
    if (!buf) return -14;
    unsigned features = rng_features();
    if (!(features & (DEVFS_RNG_RDRAND | DEVFS_RNG_RDSEED))) return -38;
    uint8_t* p = (uint8_t*)buf;
    int i = 0;
    while (i < len) {
        uint64_t v;
        if (!rng_next(features, &v)) return i ? i : -11;
        for (int k = 0; k < 8 && i < len; k++, i++)
            p[i] = (uint8_t)(v >> (k * 8));
    }
    return len;
}

/* Legacy callers cannot turn timestamps or fixed seeds into trusted entropy. */
void devfs_set_random_seed(uint64_t seed) { (void)seed; }
void devfs_add_entropy(uint64_t e) { (void)e; }

// ---- 设备回调 ----

static int urandom_read(void* buf, int len, void* priv) {
    (void)priv;
    return devfs_random_bytes(buf, len);
}

static int null_read(void* buf, int len, void* priv) {
    (void)buf; (void)len; (void)priv;
    return 0;   // EOF
}

static int zero_read(void* buf, int len, void* priv) {
    (void)priv;
    if (len < 0) return -22;
    if (buf && len > 0) memset(buf, 0, (size_t)len);
    return len;
}

static int sink_write(const void* buf, int len, void* priv) {
    (void)buf; (void)priv;
    if (len < 0) return -22;
    return len;   // 全部吞掉
}

static int tty_read(void* buf, int len, void* priv) {
    (void)buf; (void)len; (void)priv;
    return -11;   // EAGAIN: 无输入
}

static int tty_write(const void* buf, int len, void* priv) {
    (void)buf; (void)priv;
    if (len < 0) return -22;
    return len;
}

int devfs_alloc_ptmx(void) {
    if (g_pts_used >= DEVFS_MAX_PTS) return -28;   // -ENOSPC
    return g_pts_used++;
}

int devfs_getrandom(void* buf, int len, int flags) {
    /* GRND_NONBLOCK, GRND_RANDOM, GRND_INSECURE; always use secure hardware. */
    if ((flags & ~7) || ((flags & 6) == 6)) return -22;
    if (len < 0) return -22;      // -EINVAL
    if (len == 0) return 0;
    if (!buf) return -14;         // -EFAULT
    return devfs_random_bytes(buf, len);
}

// ---- 注册与操作 ----

void devfs_init(void) {
    memset(g_devices, 0, sizeof(g_devices));
    g_pts_used = 0;
    devfs_register("/dev/urandom", urandom_read, sink_write, 0);
    devfs_register("/dev/random",  urandom_read, sink_write, 0);
    devfs_register("/dev/null",    null_read,    sink_write, 0);
    devfs_register("/dev/zero",    zero_read,    sink_write, 0);
    devfs_register("/dev/tty",     tty_read,     tty_write,  0);
    devfs_register("/dev/ptmx",    tty_read,     tty_write,  0);
}

int devfs_register(const char* path, devfs_read_fn rd, devfs_write_fn wr, void* priv) {
    if (!path) return -22;
    for (int i = 0; i < DEVFS_MAX_DEVICES; i++) {
        if (g_devices[i].in_use && strcmp(g_devices[i].path, path) == 0)
            return i;   // 已存在
    }
    for (int i = 0; i < DEVFS_MAX_DEVICES; i++) {
        if (g_devices[i].in_use) continue;
        devfs_node_t* d = &g_devices[i];
        d->in_use = 1;
        int j = 0;
        for (; path[j] && j < DEVFS_PATH_MAX - 1; j++) d->path[j] = path[j];
        d->path[j] = 0;
        d->read_fn = rd;
        d->write_fn = wr;
        d->priv = priv;
        return i;
    }
    return -24;
}

int devfs_find(const char* path) {
    if (!path) return -1;
    for (int i = 0; i < DEVFS_MAX_DEVICES; i++) {
        if (g_devices[i].in_use && strcmp(g_devices[i].path, path) == 0) return i;
    }
    return -1;
}

int devfs_is_dev_path(const char* path) {
    if (!path) return 0;
    return d_starts(path, "/dev/") || strcmp(path, "/dev") == 0;
}

int devfs_read(int idx, void* buf, int len) {
    if (idx < 0 || idx >= DEVFS_MAX_DEVICES || !g_devices[idx].in_use) return -9;
    devfs_node_t* d = &g_devices[idx];
    if (!d->read_fn) return 0;
    return d->read_fn(buf, len, d->priv);
}

int devfs_write(int idx, const void* buf, int len) {
    if (idx < 0 || idx >= DEVFS_MAX_DEVICES || !g_devices[idx].in_use) return -9;
    devfs_node_t* d = &g_devices[idx];
    if (!d->write_fn) return len;
    return d->write_fn(buf, len, d->priv);
}

void devfs_reset(void) {
    memset(g_devices, 0, sizeof(g_devices));
    g_pts_used = 0;
}

devfs_node_t* devfs_node(int idx) {
    if (idx < 0 || idx >= DEVFS_MAX_DEVICES || !g_devices[idx].in_use) return 0;
    return &g_devices[idx];
}

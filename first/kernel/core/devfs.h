// devfs.h - /dev 字符设备虚拟文件系统 (B3-T3)
//
// 通过 devfs_register 注册字符设备 read/write 回调。
// /dev/urandom uses hardware random instructions; no predictable fallback.
#ifndef DEVFS_H
#define DEVFS_H

#include <stdint.h>

#define DEVFS_MAX_DEVICES 16
#define DEVFS_PATH_MAX    64
#define DEVFS_MAX_PTS     8

typedef int (*devfs_read_fn)(void* buf, int len, void* priv);
typedef int (*devfs_write_fn)(const void* buf, int len, void* priv);

typedef struct {
    int           in_use;
    char          path[DEVFS_PATH_MAX];
    devfs_read_fn read_fn;
    devfs_write_fn write_fn;
    void*         priv;
} devfs_node_t;

void devfs_init(void);
int  devfs_register(const char* path, devfs_read_fn rd, devfs_write_fn wr, void* priv);
int  devfs_find(const char* path);
int  devfs_is_dev_path(const char* path);

int  devfs_read(int idx, void* buf, int len);
int  devfs_write(int idx, const void* buf, int len);

// 字符设备原语
// Returns bytes read (possibly short), -ENOSYS without a hardware source,
// or -EAGAIN if it is temporarily unavailable. Never synthesizes entropy.
int  devfs_random_bytes(void* buf, int len);
// Compatibility no-ops: caller-controlled seeds are not trusted entropy.
void devfs_set_random_seed(uint64_t seed);
void devfs_add_entropy(uint64_t e);
int  devfs_alloc_ptmx(void);
int  devfs_getrandom(void* buf, int len, int flags);

void devfs_reset(void);
devfs_node_t* devfs_node(int idx);

#endif // DEVFS_H

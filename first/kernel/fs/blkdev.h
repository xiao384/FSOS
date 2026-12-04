// blkdev.h - M0-T4 块设备抽象（ATA 为后端）
#ifndef BLKDEV_H
#define BLKDEV_H

#include <stdint.h>

typedef enum {
    BLKDEV_OFFLINE = 0,
    BLKDEV_READY,
    BLKDEV_READONLY,
    BLKDEV_ERROR
} blkdev_state_t;

#define BLKDEV_CAP_NO_FLUSH  (1u << 0)
#define BLKDEV_MAX           4

typedef struct blkdev blkdev_t;

typedef struct {
    int      (*read)(blkdev_t* dev, uint64_t lba, uint32_t count, void* buf);
    int      (*write)(blkdev_t* dev, uint64_t lba, uint32_t count, const void* buf);
    int      (*flush)(blkdev_t* dev);
    uint64_t (*capacity)(blkdev_t* dev);
    int      (*state)(blkdev_t* dev);
} blkdev_ops_t;

struct blkdev {
    const blkdev_ops_t* ops;
    void*               priv;
    uint32_t            sector_size;
    uint64_t            capacity_sectors;
    char                name[16];
    uint32_t            caps;
};

int       blkdev_init(void);
int       blkdev_register(blkdev_t* dev);
blkdev_t* blkdev_get(const char* name);
blkdev_t* blkdev_ata(void);

int       blkdev_read(blkdev_t* dev, uint64_t lba, uint32_t count, void* buf);
int       blkdev_write(blkdev_t* dev, uint64_t lba, uint32_t count, const void* buf);
int       blkdev_flush(blkdev_t* dev);
uint64_t  blkdev_capacity(blkdev_t* dev);
int       blkdev_state(blkdev_t* dev);

int       blkdev_selftest(void);

#endif // BLKDEV_H
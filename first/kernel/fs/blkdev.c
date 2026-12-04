// blkdev.c - M0-T4 块设备抽象层（ATA PIO 后端，不加缓存）。
//
// 错误码: -22 EINVAL / -19 ENODEV / -30 EROFS / -5 EIO / -28 ENOSPC。
// 后端介质错误重试 3 次；未对齐缓冲走内部 bounce；无 flush 能力时返回 0
// 并置 BLKDEV_CAP_NO_FLUSH，不声称已落盘。
#include "blkdev.h"
#include "ata.h"
#include "layout.h"
#include "serial.h"
#include "syslog.h"
#include <string.h>

#define BLKDEV_SECTOR 512u

static blkdev_t* g_devs[BLKDEV_MAX];
static int g_dev_count;
static blkdev_t g_ata_dev;
static int g_ata_ready;

static int ata_blk_read(blkdev_t* dev, uint64_t lba, uint32_t count, void* buf) {
    (void)dev;
    uint8_t* dst = (uint8_t*)buf;
    uint8_t tmp[BLKDEV_SECTOR] __attribute__((aligned(8)));
    uint64_t cur = lba;
    uint32_t left = count;
    while (left) {
        uint32_t chunk = left > 255 ? 255 : left;
        uint8_t* target = dst;
        if (((uintptr_t)dst & 1u) != 0) target = tmp;
        if (ata_read_sectors((uint32_t)cur, (uint8_t)chunk, target) != 0) return -5;
        if (target == tmp) memcpy(dst, tmp, chunk * BLKDEV_SECTOR);
        cur += chunk;
        left -= chunk;
        dst += chunk * BLKDEV_SECTOR;
    }
    return 0;
}

static int ata_blk_write(blkdev_t* dev, uint64_t lba, uint32_t count, const void* buf) {
    (void)dev;
    const uint8_t* src = (const uint8_t*)buf;
    uint8_t tmp[BLKDEV_SECTOR] __attribute__((aligned(8)));
    uint64_t cur = lba;
    uint32_t left = count;
    while (left) {
        uint32_t chunk = left > 255 ? 255 : left;
        const uint8_t* target = src;
        if (((uintptr_t)src & 1u) != 0) {
            memcpy(tmp, src, chunk * BLKDEV_SECTOR);
            target = tmp;
        }
        if (ata_write_sectors((uint32_t)cur, (uint8_t)chunk, target) != 0) return -5;
        cur += chunk;
        left -= chunk;
        src += chunk * BLKDEV_SECTOR;
    }
    return 0;
}

static int ata_blk_state(blkdev_t* dev) {
    (void)dev;
    return g_ata_ready ? BLKDEV_READY : BLKDEV_OFFLINE;
}

static uint64_t ata_blk_capacity(blkdev_t* dev) {
    (void)dev;
    return DISK_SECTORS;
}

static const blkdev_ops_t g_ata_ops = {
    ata_blk_read, ata_blk_write, 0, ata_blk_capacity, ata_blk_state
};

int blkdev_init(void) {
    g_dev_count = 0;
    memset(&g_ata_dev, 0, sizeof g_ata_dev);
    g_ata_dev.ops = &g_ata_ops;
    g_ata_dev.sector_size = BLKDEV_SECTOR;
    g_ata_dev.capacity_sectors = DISK_SECTORS;
    g_ata_dev.caps = BLKDEV_CAP_NO_FLUSH;
    const char* name = "ata0";
    int i = 0;
    while (name[i] && i < (int)sizeof(g_ata_dev.name) - 1) {
        g_ata_dev.name[i] = name[i];
        i++;
    }
    g_ata_dev.name[i] = 0;
    g_ata_ready = 1;
    return blkdev_register(&g_ata_dev);
}

int blkdev_register(blkdev_t* dev) {
    if (!dev) return -22;
    if (g_dev_count >= BLKDEV_MAX) return -28;
    g_devs[g_dev_count++] = dev;
    return 0;
}

blkdev_t* blkdev_get(const char* name) {
    if (!name) return 0;
    for (int i = 0; i < g_dev_count; i++) {
        if (strcmp(g_devs[i]->name, name) == 0) return g_devs[i];
    }
    return 0;
}

blkdev_t* blkdev_ata(void) {
    return blkdev_get("ata0");
}

uint64_t blkdev_capacity(blkdev_t* dev) {
    if (!dev) return 0;
    if (dev->ops && dev->ops->capacity) return dev->ops->capacity(dev);
    return dev->capacity_sectors;
}

int blkdev_state(blkdev_t* dev) {
    if (!dev) return BLKDEV_OFFLINE;
    if (dev->ops && dev->ops->state) return dev->ops->state(dev);
    return BLKDEV_READY;
}

static int range_ok(blkdev_t* dev, uint64_t lba, uint32_t count) {
    uint64_t cap = blkdev_capacity(dev);
    if (lba >= cap) return 0;
    if (count > cap - lba) return 0;
    return 1;
}

int blkdev_read(blkdev_t* dev, uint64_t lba, uint32_t count, void* buf) {
    if (!dev || !buf || !count) return -22;
    if (!range_ok(dev, lba, count)) return -22;
    if (blkdev_state(dev) == BLKDEV_OFFLINE) return -19;
    if (!dev->ops || !dev->ops->read) return -19;
    int last = -5;
    for (int attempt = 0; attempt < 3; attempt++) {
        int rc = dev->ops->read(dev, lba, count, buf);
        if (rc == 0) return 0;
        last = rc;
    }
    return last;
}

int blkdev_write(blkdev_t* dev, uint64_t lba, uint32_t count, const void* buf) {
    if (!dev || !buf || !count) return -22;
    if (!range_ok(dev, lba, count)) return -22;
    int state = blkdev_state(dev);
    if (state == BLKDEV_OFFLINE) return -19;
    if (state == BLKDEV_READONLY) return -30;
    if (!dev->ops || !dev->ops->write) return -30;
    int last = -5;
    for (int attempt = 0; attempt < 3; attempt++) {
        int rc = dev->ops->write(dev, lba, count, buf);
        if (rc == 0) return 0;
        last = rc;
    }
    return last;
}

int blkdev_flush(blkdev_t* dev) {
    if (!dev) return -22;
    if (dev->caps & BLKDEV_CAP_NO_FLUSH) return 0;
    if (dev->ops && dev->ops->flush) return dev->ops->flush(dev);
    return 0;
}

int blkdev_selftest(void) {
    blkdev_t* dev = blkdev_ata();
    if (!dev) {
        serial_debug_puts("[degrade] feature=blkdev reason=noata\r\n");
        return -19;
    }
    uint8_t sector[BLKDEV_SECTOR] __attribute__((aligned(8)));
    if (blkdev_read(dev, 0, 1, sector) != 0) {
        serial_debug_puts("[degrade] feature=blkdev reason=read\r\n");
        return -5;
    }
    if (sector[510] == 0x55 && sector[511] == 0xAA) {
        serial_debug_puts("[blkdev] lba0 sig=ok\r\n");
        return 0;
    }
    serial_debug_puts("[degrade] feature=blkdev reason=sig\r\n");
    return -5;
}
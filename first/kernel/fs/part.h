// part.h - M0-T5 分区表解析（保护型 MBR -> GPT / MBR / 整盘模式）
#ifndef PART_H
#define PART_H

#include "blkdev.h"
#include "layout.h"

#define PART_MAX_ENTRIES 128

typedef struct {
    uint8_t  type;
    uint64_t start_lba;
    uint64_t sectors;
    uint8_t  role;          // PART_ROLE_*
    char     guid[37];
    int      valid;
} part_entry_t;

typedef struct {
    int          mode;      // 0=raw, 1=mbr, 2=gpt
    int          count;
    int          used_backup;
    part_entry_t entries[PART_MAX_ENTRIES];
} part_table_t;

int part_probe(blkdev_t* disk, part_table_t* out);
int part_open(blkdev_t* disk, int index, blkdev_t* out);
int part_selftest(void);

#endif // PART_H
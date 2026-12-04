// fsosfs.h - M0-T6 FSOS-FS v2 最小可写闭环
#ifndef FSOSFS_H
#define FSOSFS_H

#include "blkdev.h"

#define FS2_MAGIC        0x53465346u   /* "FSFS" */
#define FS2_VERSION      2
#define FS2_BLOCK_SIZE   4096u
#define FS2_SECTOR       512u
#define FS2_MAX_BLOCKS   4096u          /* 最小闭环 16MB */
#define FS2_MAX_NAME     54
#define FS2_MAX_EXTENTS  4
#define FS2_ROOT_INO     1u
#define FS2_INODE_BLOCKS 16u            /* 1024 inodes */
#define FS2_DIR_BLOCKS   16u
#define FS2_DATA_START   (2u + FS2_INODE_BLOCKS + FS2_DIR_BLOCKS)

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t block_size;
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint32_t root_ino;
    uint32_t journal_ino;
    uint32_t journal_start;
    uint32_t journal_blocks;
    uint8_t  uuid[16];
    uint32_t checksum;
    uint32_t pad;
} fs2_super_t;

typedef struct {
    uint32_t ino;
    uint16_t mode;
    uint16_t nlink;
    uint64_t size;
    uint32_t blocks;
    uint8_t  extent_count;
    uint8_t  flags;
    uint64_t extents[FS2_MAX_EXTENTS];
    uint32_t checksum;
    uint8_t  pad[6];
} fs2_inode_t;

typedef struct {
    uint32_t ino;
    uint8_t  type;
    uint8_t  name_len;
    char     name[FS2_MAX_NAME];
    uint32_t pad;
} fs2_dirent_t;

typedef struct {
    blkdev_t* dev;
    uint64_t  start_lba;
    uint64_t  blocks;
    uint64_t  free_blocks;
    uint32_t  root_ino;
    uint32_t  journal_start;
    uint32_t  journal_blocks;
    uint32_t  journal_seq;
    uint32_t  journal_used;
    uint8_t   bitmap[FS2_MAX_BLOCKS / 8];
    int       mounted;
} fs2_fs_t;

#define FS2_MODE_FILE 0x8000u
#define FS2_MODE_DIR  0x4000u

int  fs2_format(blkdev_t* dev, uint64_t start_lba, uint64_t blocks);
int  fs2_mount(blkdev_t* dev, uint64_t start_lba, uint64_t blocks, fs2_fs_t* fs);
int  fs2_sync(fs2_fs_t* fs);
int  fs2_statfs(fs2_fs_t* fs, uint64_t* total, uint64_t* free_blocks);
int  fs2_check(fs2_fs_t* fs);
int  fs2_block_read(fs2_fs_t* fs, uint64_t blk, void* buf);
int  fs2_block_write(fs2_fs_t* fs, uint64_t blk, const void* buf);
int  fs2_recover(fs2_fs_t* fs);
int  journal_write_block(fs2_fs_t* fs, uint64_t target, const void* data);

int  fs2_create(fs2_fs_t* fs, const char* name, uint16_t mode, uint32_t* out_ino);
int  fs2_write(fs2_fs_t* fs, uint32_t ino, const void* buf, uint64_t len);
int  fs2_read(fs2_fs_t* fs, uint32_t ino, void* buf, uint64_t len, uint64_t* out_len);
int  fs2_unlink(fs2_fs_t* fs, const char* name);
int  fs2_rename(fs2_fs_t* fs, const char* old_name, const char* new_name);
int  fs2_enumerate(fs2_fs_t* fs, uint32_t index, char* name, int name_cap,
                   uint32_t* out_ino);

#endif // FSOSFS_H
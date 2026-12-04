// fsosfs.c - M0-T6 FSOS-FS v2 最小可写闭环。
//
// 布局（块号，块 = 4096B）:
//   0 超级块 | 1 位图 | 2..17 inode 表 | 18..33 根目录 | 34.. 数据块
// 最小闭环: 顺序 append 写、单级 4 extent、线性目录；不做预读/块缓存。
#include "fsosfs.h"
#include <string.h>

#define FS2_EUCLEAN (-117)

static uint32_t crc32_ieee(const void* data, uint32_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return ~crc;
}

int fs2_block_read(fs2_fs_t* fs, uint64_t blk, void* buf) {
    if (blk >= fs->blocks) return -22;
    return blkdev_read(fs->dev, fs->start_lba + blk * (FS2_BLOCK_SIZE / FS2_SECTOR),
                       FS2_BLOCK_SIZE / FS2_SECTOR, buf);
}

int fs2_block_write(fs2_fs_t* fs, uint64_t blk, const void* buf) {
    if (blk >= fs->blocks) return -22;
    return blkdev_write(fs->dev, fs->start_lba + blk * (FS2_BLOCK_SIZE / FS2_SECTOR),
                        FS2_BLOCK_SIZE / FS2_SECTOR, buf);
}

static int bit_get(const uint8_t* map, uint64_t i) {
    return (map[i >> 3] >> (i & 7)) & 1;
}

static void bit_set(uint8_t* map, uint64_t i, int v) {
    if (v) map[i >> 3] |= (uint8_t)(1u << (i & 7));
    else   map[i >> 3] &= (uint8_t)~(1u << (i & 7));
}

static int super_valid(const fs2_super_t* s) {
    if (s->magic != FS2_MAGIC || s->version != FS2_VERSION ||
        s->block_size != FS2_BLOCK_SIZE) return 0;
    fs2_super_t copy = *s;
    copy.checksum = 0;
    return crc32_ieee(&copy, (uint32_t)sizeof copy) == s->checksum;
}

static int super_write(fs2_fs_t* fs) {
    fs2_super_t s;
    memset(&s, 0, sizeof s);
    s.magic = FS2_MAGIC;
    s.version = FS2_VERSION;
    s.block_size = FS2_BLOCK_SIZE;
    s.total_blocks = fs->blocks;
    s.free_blocks = fs->free_blocks;
    s.root_ino = FS2_ROOT_INO;
    s.journal_ino = 0;
    s.journal_start = fs->journal_start;
    s.journal_blocks = fs->journal_blocks;
    for (int i = 0; i < 16; i++) s.uuid[i] = (uint8_t)(0x40 + i);
    s.checksum = 0;
    s.checksum = crc32_ieee(&s, (uint32_t)sizeof s);
    uint8_t blk[FS2_BLOCK_SIZE];
    memset(blk, 0, sizeof blk);
    memcpy(blk, &s, sizeof s);
    return fs2_block_write(fs, 0, blk);
}

static int inode_read(fs2_fs_t* fs, uint32_t ino, fs2_inode_t* out) {
    if (ino == 0 || ino >= FS2_INODE_BLOCKS * (FS2_BLOCK_SIZE / 64)) return -22;
    uint8_t blk[FS2_BLOCK_SIZE];
    uint64_t blkno = 2 + ino / (FS2_BLOCK_SIZE / 64);
    if (fs2_block_read(fs, blkno, blk) != 0) return -5;
    memcpy(out, blk + (ino % (FS2_BLOCK_SIZE / 64)) * 64, 64);
    return 0;
}

static int inode_write(fs2_fs_t* fs, uint32_t ino, const fs2_inode_t* in) {
    uint8_t blk[FS2_BLOCK_SIZE];
    uint64_t blkno = 2 + ino / (FS2_BLOCK_SIZE / 64);
    if (fs2_block_read(fs, blkno, blk) != 0) return -5;
    memcpy(blk + (ino % (FS2_BLOCK_SIZE / 64)) * 64, in, 64);
    return journal_write_block(fs, blkno, blk);
}

static int inode_alloc(fs2_fs_t* fs, uint32_t* out) {
    for (uint32_t ino = 2; ino < FS2_INODE_BLOCKS * (FS2_BLOCK_SIZE / 64); ino++) {
        fs2_inode_t in;
        if (inode_read(fs, ino, &in) != 0) return -5;
        if (in.mode == 0) { *out = ino; return 0; }
    }
    return -28;
}

static uint64_t extent_block(uint64_t e) { return e & 0xFFFFFFFFFFFFULL; }
static uint64_t extent_len(uint64_t e) { return (e >> 48) & 0xFFFFULL; }

static uint64_t extent_pack(uint64_t blk, uint64_t len) {
    return (blk & 0xFFFFFFFFFFFFULL) | ((len & 0xFFFFULL) << 48);
}

static uint64_t alloc_block(fs2_fs_t* fs) {
    uint64_t limit = fs->journal_start ? fs->journal_start : fs->blocks;
    for (uint64_t b = FS2_DATA_START; b < limit; b++) {
        if (!bit_get(fs->bitmap, b)) {
            bit_set(fs->bitmap, b, 1);
            if (fs->free_blocks) fs->free_blocks--;
            return b;
        }
    }
    return 0;
}

static int dir_find(fs2_fs_t* fs, const char* name, uint32_t* out_ino,
                    uint32_t* out_blk, uint32_t* out_slot) {
    uint8_t blk[FS2_BLOCK_SIZE];
    for (uint32_t b = 0; b < FS2_DIR_BLOCKS; b++) {
        if (fs2_block_read(fs, 2 + FS2_INODE_BLOCKS + b, blk) != 0) return -5;
        fs2_dirent_t* d = (fs2_dirent_t*)blk;
        for (uint32_t i = 0; i < FS2_BLOCK_SIZE / 64; i++) {
            if (d[i].ino && d[i].name_len &&
                strncmp(d[i].name, name, FS2_MAX_NAME) == 0) {
                if (out_ino) *out_ino = d[i].ino;
                if (out_blk) *out_blk = b;
                if (out_slot) *out_slot = i;
                return 0;
            }
        }
    }
    return -2;
}

static int dir_add(fs2_fs_t* fs, const char* name, uint32_t ino, uint8_t type) {
    uint8_t blk[FS2_BLOCK_SIZE];
    uint32_t len = (uint32_t)strlen(name);
    if (len == 0 || len > FS2_MAX_NAME) return -22;
    for (uint32_t b = 0; b < FS2_DIR_BLOCKS; b++) {
        if (fs2_block_read(fs, 2 + FS2_INODE_BLOCKS + b, blk) != 0) return -5;
        fs2_dirent_t* d = (fs2_dirent_t*)blk;
        for (uint32_t i = 0; i < FS2_BLOCK_SIZE / 64; i++) {
            if (d[i].ino == 0) {
                d[i].ino = ino;
                d[i].type = type;
                d[i].name_len = (uint8_t)len;
                memset(d[i].name, 0, FS2_MAX_NAME);
                memcpy(d[i].name, name, len);
                return journal_write_block(fs, 2 + FS2_INODE_BLOCKS + b, blk);
            }
        }
    }
    return -28;
}

static int dir_release(fs2_fs_t* fs, uint32_t blk, uint32_t slot) {
    uint8_t buf[FS2_BLOCK_SIZE];
    if (fs2_block_read(fs, 2 + FS2_INODE_BLOCKS + blk, buf) != 0) return -5;
    fs2_dirent_t* d = (fs2_dirent_t*)buf;
    d[slot].ino = 0;
    return journal_write_block(fs, 2 + FS2_INODE_BLOCKS + blk, buf);
}

int fs2_format(blkdev_t* dev, uint64_t start_lba, uint64_t blocks) {
    if (!dev || blocks < FS2_DATA_START + 8 || blocks > FS2_MAX_BLOCKS) return -22;
    fs2_fs_t fs;
    memset(&fs, 0, sizeof fs);
    fs.dev = dev;
    fs.start_lba = start_lba;
    fs.blocks = blocks;
    fs.root_ino = FS2_ROOT_INO;
    uint64_t jblocks = blocks / 8;
    if (jblocks < 256) jblocks = 256;
    if (jblocks > 2048) jblocks = 2048;
    if (jblocks > blocks / 2) jblocks = blocks / 2;
    fs.journal_start = (uint32_t)(blocks - jblocks);
    fs.journal_blocks = (uint32_t)jblocks;
    fs.free_blocks = blocks - FS2_DATA_START - jblocks;
    fs.mounted = 1;

    for (uint64_t b = 0; b < FS2_DATA_START; b++) bit_set(fs.bitmap, b, 1);
    for (uint64_t b = fs.journal_start; b < blocks; b++) bit_set(fs.bitmap, b, 1);
    uint8_t blk[FS2_BLOCK_SIZE];
    memset(blk, 0, sizeof blk);
    memcpy(blk, fs.bitmap, sizeof fs.bitmap);
    if (fs2_block_write(&fs, 1, blk) != 0) return -5;

    for (uint64_t b = 2; b < FS2_DATA_START; b++)
        if (fs2_block_write(&fs, b, blk) != 0) return -5;

    fs2_inode_t root;
    memset(&root, 0, sizeof root);
    root.ino = FS2_ROOT_INO;
    root.mode = FS2_MODE_DIR;
    root.nlink = 1;
    root.size = FS2_DIR_BLOCKS * FS2_BLOCK_SIZE;
    root.blocks = FS2_DIR_BLOCKS;
    root.extent_count = 1;
    root.extents[0] = extent_pack(2 + FS2_INODE_BLOCKS, FS2_DIR_BLOCKS);
    if (inode_write(&fs, FS2_ROOT_INO, &root) != 0) return -5;

    uint8_t dir[FS2_BLOCK_SIZE];
    memset(dir, 0, sizeof dir);
    fs2_dirent_t* d = (fs2_dirent_t*)dir;
    d[0].ino = FS2_ROOT_INO; d[0].type = 2; d[0].name_len = 1; d[0].name[0] = '.';
    d[1].ino = FS2_ROOT_INO; d[1].type = 2; d[1].name_len = 2; d[1].name[0] = '.'; d[1].name[1] = '.';
    if (fs2_block_write(&fs, 2 + FS2_INODE_BLOCKS, dir) != 0) return -5;

    for (uint64_t b = fs.journal_start; b < blocks; b++)
        if (fs2_block_write(&fs, b, blk) != 0) return -5;

    return super_write(&fs) == 0 ? fs2_sync(&fs) : -5;
}

int fs2_mount(blkdev_t* dev, uint64_t start_lba, uint64_t blocks, fs2_fs_t* fs) {
    if (!dev || !fs || blocks < FS2_DATA_START + 8 || blocks > FS2_MAX_BLOCKS) return -22;
    uint8_t blk[FS2_BLOCK_SIZE];
    if (blkdev_read(dev, start_lba, 8, blk) != 0) return -5;
    fs2_super_t s;
    memcpy(&s, blk, sizeof s);
    if (!super_valid(&s)) return FS2_EUCLEAN;
    if (s.total_blocks != blocks) return -22;
    if (blkdev_read(dev, start_lba + 8, 8, blk) != 0) return -5;
    memset(fs, 0, sizeof *fs);
    fs->dev = dev;
    fs->start_lba = start_lba;
    fs->blocks = blocks;
    fs->free_blocks = s.free_blocks;
    fs->root_ino = s.root_ino;
    fs->journal_start = s.journal_start;
    fs->journal_blocks = s.journal_blocks;
    memcpy(fs->bitmap, blk, sizeof fs->bitmap);
    fs->mounted = 1;
    return fs2_recover(fs);
}

int fs2_sync(fs2_fs_t* fs) {
    if (!fs || !fs->mounted) return -22;
    uint8_t blk[FS2_BLOCK_SIZE];
    memset(blk, 0, sizeof blk);
    memcpy(blk, fs->bitmap, sizeof fs->bitmap);
    if (fs2_block_write(fs, 1, blk) != 0) return -5;
    if (super_write(fs) != 0) return -5;
    return blkdev_flush(fs->dev);
}

int fs2_statfs(fs2_fs_t* fs, uint64_t* total, uint64_t* free_blocks) {
    if (!fs || !fs->mounted) return -22;
    if (total) *total = fs->blocks;
    if (free_blocks) *free_blocks = fs->free_blocks;
    return 0;
}

int fs2_check(fs2_fs_t* fs) {
    if (!fs || !fs->mounted) return -22;
    uint8_t blk[FS2_BLOCK_SIZE];
    if (blkdev_read(fs->dev, fs->start_lba, 8, blk) != 0) return -5;
    fs2_super_t s;
    memcpy(&s, blk, sizeof s);
    return super_valid(&s) ? 0 : FS2_EUCLEAN;
}

int fs2_create(fs2_fs_t* fs, const char* name, uint16_t mode, uint32_t* out_ino) {
    if (!fs || !fs->mounted || !name) return -22;
    if (dir_find(fs, name, 0, 0, 0) == 0) return -17;   /* EEXIST */
    uint32_t ino = 0;
    int rc = inode_alloc(fs, &ino);
    if (rc) return rc;
    fs2_inode_t in;
    memset(&in, 0, sizeof in);
    in.ino = ino;
    in.mode = (uint16_t)(FS2_MODE_FILE | (mode & 0x0FFF));
    in.nlink = 1;
    if (inode_write(fs, ino, &in) != 0) return -5;
    rc = dir_add(fs, name, ino, 1);
    if (rc) return rc;
    if (out_ino) *out_ino = ino;
    return 0;
}

int fs2_write(fs2_fs_t* fs, uint32_t ino, const void* buf, uint64_t len) {
    if (!fs || !fs->mounted || !buf) return -22;
    fs2_inode_t in;
    if (inode_read(fs, ino, &in) != 0) return -22;
    const uint8_t* src = (const uint8_t*)buf;
    uint64_t off = in.size;
    uint64_t left = len;
    while (left) {
        uint64_t blkno = 0;
        uint64_t idx = off / FS2_BLOCK_SIZE;
        uint64_t in_blk = off % FS2_BLOCK_SIZE;
        uint32_t chunk = (uint32_t)(FS2_BLOCK_SIZE - in_blk);
        if (chunk > left) chunk = (uint32_t)left;
        uint64_t cursor = 0;
        int found = 0;
        for (int e = 0; e < in.extent_count; e++) {
            uint64_t elen = extent_len(in.extents[e]);
            if (idx < cursor + elen) {
                blkno = extent_block(in.extents[e]) + (idx - cursor);
                found = 1;
                break;
            }
            cursor += elen;
        }
        if (!found) {
            if (idx != cursor) return -28;
            uint64_t nb = alloc_block(fs);
            if (!nb) return -28;
            if (in.extent_count > 0) {
                uint64_t* last = &in.extents[in.extent_count - 1];
                if (extent_block(*last) + extent_len(*last) == nb &&
                    extent_len(*last) < 0xFFFF) {
                    *last = extent_pack(extent_block(*last), extent_len(*last) + 1);
                } else if (in.extent_count < FS2_MAX_EXTENTS) {
                    in.extents[in.extent_count++] = extent_pack(nb, 1);
                } else {
                    bit_set(fs->bitmap, nb, 0);
                    fs->free_blocks++;
                    return -28;
                }
            } else {
                in.extents[0] = extent_pack(nb, 1);
                in.extent_count = 1;
            }
            blkno = nb;
            in.blocks++;
        }
        uint8_t block[FS2_BLOCK_SIZE];
        if (fs2_block_read(fs, blkno, block) != 0) return -5;
        memcpy(block + in_blk, src, chunk);
        if (fs2_block_write(fs, blkno, block) != 0) return -5;
        src += chunk;
        off += chunk;
        left -= chunk;
    }
    in.size = off;
    if (inode_write(fs, ino, &in) != 0) return -5;
    return 0;
}

int fs2_read(fs2_fs_t* fs, uint32_t ino, void* buf, uint64_t len, uint64_t* out_len) {
    if (!fs || !fs->mounted || !buf) return -22;
    fs2_inode_t in;
    if (inode_read(fs, ino, &in) != 0) return -22;
    uint64_t want = len < in.size ? len : in.size;
    uint8_t* dst = (uint8_t*)buf;
    uint64_t off = 0, cursor = 0;
    for (int e = 0; e < in.extent_count && off < want; e++) {
        uint64_t base = extent_block(in.extents[e]);
        uint64_t elen = extent_len(in.extents[e]);
        for (uint64_t j = 0; j < elen && off < want; j++) {
            uint8_t block[FS2_BLOCK_SIZE];
            if (fs2_block_read(fs, base + j, block) != 0) return -5;
            uint64_t take = FS2_BLOCK_SIZE;
            if (take > want - off) take = want - off;
            memcpy(dst + off, block, take);
            off += take;
        }
        cursor += elen;
    }
    if (out_len) *out_len = off;
    return 0;
}

int fs2_unlink(fs2_fs_t* fs, const char* name) {
    if (!fs || !fs->mounted || !name) return -22;
    uint32_t ino = 0, blk = 0, slot = 0;
    int rc = dir_find(fs, name, &ino, &blk, &slot);
    if (rc) return rc;
    fs2_inode_t in;
    if (inode_read(fs, ino, &in) != 0) return -5;
    for (int e = 0; e < in.extent_count; e++) {
        uint64_t base = extent_block(in.extents[e]);
        uint64_t elen = extent_len(in.extents[e]);
        for (uint64_t j = 0; j < elen; j++) {
            if (bit_get(fs->bitmap, base + j)) {
                bit_set(fs->bitmap, base + j, 0);
                fs->free_blocks++;
            }
        }
    }
    in.mode = 0;
    in.size = 0;
    in.blocks = 0;
    in.extent_count = 0;
    if (inode_write(fs, ino, &in) != 0) return -5;
    return dir_release(fs, blk, slot);
}

int fs2_rename(fs2_fs_t* fs, const char* old_name, const char* new_name) {
    if (!fs || !fs->mounted || !old_name || !new_name) return -22;
    uint32_t len = (uint32_t)strlen(new_name);
    if (len == 0 || len > FS2_MAX_NAME) return -22;
    if (dir_find(fs, new_name, 0, 0, 0) == 0) return -17;
    uint32_t blk = 0, slot = 0;
    int rc = dir_find(fs, old_name, 0, &blk, &slot);
    if (rc) return rc;
    uint8_t buf[FS2_BLOCK_SIZE];
    if (fs2_block_read(fs, 2 + FS2_INODE_BLOCKS + blk, buf) != 0) return -5;
    fs2_dirent_t* d = (fs2_dirent_t*)buf;
    memset(d[slot].name, 0, FS2_MAX_NAME);
    memcpy(d[slot].name, new_name, len);
    d[slot].name_len = (uint8_t)len;
    return journal_write_block(fs, 2 + FS2_INODE_BLOCKS + blk, buf);
}

int fs2_enumerate(fs2_fs_t* fs, uint32_t index, char* name, int name_cap,
                  uint32_t* out_ino) {
    if (!fs || !fs->mounted || !name || name_cap <= 0) return -22;
    uint32_t seen = 0;
    uint8_t buf[FS2_BLOCK_SIZE];
    for (uint32_t b = 0; b < FS2_DIR_BLOCKS; b++) {
        if (fs2_block_read(fs, 2 + FS2_INODE_BLOCKS + b, buf) != 0) return -5;
        fs2_dirent_t* d = (fs2_dirent_t*)buf;
        for (uint32_t i = 0; i < FS2_BLOCK_SIZE / 64; i++) {
            if (!d[i].ino || d[i].name_len == 0) continue;
            if (d[i].name[0] == '.' &&
                (d[i].name_len == 1 || (d[i].name_len == 2 && d[i].name[1] == '.')))
                continue;
            if (seen == index) {
                int n = d[i].name_len < name_cap - 1 ? d[i].name_len : name_cap - 1;
                memcpy(name, d[i].name, n);
                name[n] = 0;
                if (out_ino) *out_ino = d[i].ino;
                return 0;
            }
            seen++;
        }
    }
    return -2;
}
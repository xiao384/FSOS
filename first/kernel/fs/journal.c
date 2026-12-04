// journal.c - M0-T7 环形日志与挂载重放（最小事务）。
//
// 每条事务 2 块: header + data。序列:
//   BEGIN -> DATA -> COMMIT(crc32) -> 就地写回 -> END
// 重放: 有 COMMIT 且 CRC 一致 -> 就地写回（幂等）；无 COMMIT -> 丢弃。
#include "fsosfs.h"
#include <string.h>

#define J_MAGIC   0x4E524A46u   /* "FJRN" */
#define J_BEGIN   1u
#define J_COMMIT  2u
#define J_END     3u
#define J_EUCLEAN (-117)

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint32_t state;
    uint32_t target;
    uint32_t crc;
    uint32_t pad;
} j_hdr_t;

static uint32_t j_crc32(const void* data, uint32_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return ~crc;
}

static uint32_t journal_slots(fs2_fs_t* fs) {
    return fs->journal_blocks / 2;
}

int journal_write_block(fs2_fs_t* fs, uint64_t target, const void* data) {
    if (!fs || !fs->mounted || !data) return -22;
    uint32_t slots = journal_slots(fs);
    if (slots == 0) return -95;

    if (target >= fs->journal_start) return -22;

    uint32_t seq = fs->journal_seq + 1;
    uint32_t slot = (seq - 1) % slots;
    uint64_t hdr_blk = fs->journal_start + slot * 2;
    uint64_t data_blk = hdr_blk + 1;
    uint8_t blk[FS2_BLOCK_SIZE];
    /* 槽满判定: 仅拒绝覆盖“未提交(BEGIN)”的旧事务；END/COMMIT 可被覆盖。 */
    if (fs2_block_read(fs, hdr_blk, blk) == 0) {
        j_hdr_t old;
        memcpy(&old, blk, sizeof old);
        if (old.magic == J_MAGIC && old.state == J_BEGIN) return -28;
    }
    j_hdr_t h;
    memset(&h, 0, sizeof h);
    h.magic = J_MAGIC;
    h.seq = seq;
    h.state = J_BEGIN;
    h.target = (uint32_t)target;
    memset(blk, 0, sizeof blk);
    memcpy(blk, &h, sizeof h);
    if (fs2_block_write(fs, hdr_blk, blk) != 0) return -5;
    if (fs2_block_write(fs, data_blk, data) != 0) return -5;

    h.state = J_COMMIT;
    h.crc = j_crc32(data, FS2_BLOCK_SIZE);
    memset(blk, 0, sizeof blk);
    memcpy(blk, &h, sizeof h);
    if (fs2_block_write(fs, hdr_blk, blk) != 0) return -5;
    if (fs2_block_write(fs, target, data) != 0) return -5;

    h.state = J_END;
    memset(blk, 0, sizeof blk);
    memcpy(blk, &h, sizeof h);
    if (fs2_block_write(fs, hdr_blk, blk) != 0) return -5;

    fs->journal_seq = seq;
    fs->journal_used++;
    return 0;
}

int fs2_recover(fs2_fs_t* fs) {
    if (!fs || !fs->mounted) return -22;
    uint32_t slots = journal_slots(fs);
    if (slots == 0) return 0;
    uint32_t max_seq = fs->journal_seq;
    uint8_t hdr_blk[FS2_BLOCK_SIZE];
    uint8_t data[FS2_BLOCK_SIZE];
    for (uint32_t i = 0; i < slots; i++) {
        if (fs2_block_read(fs, fs->journal_start + i * 2, hdr_blk) != 0) return -5;
        j_hdr_t h;
        memcpy(&h, hdr_blk, sizeof h);
        if (h.magic != J_MAGIC) continue;
        if (h.state != J_COMMIT) continue;
        if (fs2_block_read(fs, fs->journal_start + i * 2 + 1, data) != 0) return -5;
        if (j_crc32(data, FS2_BLOCK_SIZE) != h.crc) return J_EUCLEAN;
        if (h.target >= fs->journal_start) return J_EUCLEAN;
        if (fs2_block_write(fs, h.target, data) != 0) return -5;
        if (h.seq > max_seq) max_seq = h.seq;
    }
    fs->journal_seq = max_seq;
    fs->journal_used = 0;
    return 0;
}
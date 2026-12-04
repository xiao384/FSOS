// part.c - M0-T5 保护型 MBR / GPT / MBR 扩展链 / 整盘模式解析。
#include "part.h"
#include "serial.h"
#include <string.h>

#define PART_MODE_RAW 0
#define PART_MODE_MBR 1
#define PART_MODE_GPT 2

#define PART_SECTOR 512u

static part_table_t g_table;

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

static const uint8_t k_guid_esp[16] = {
    0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
    0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B
};
static const uint8_t k_guid_system[16] = {
    0x53, 0x46, 0x53, 0x4F, 0x00, 0x00, 0x00, 0x40,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01
};
static const uint8_t k_guid_data[16] = {
    0x53, 0x46, 0x53, 0x4F, 0x00, 0x00, 0x00, 0x40,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02
};
static const uint8_t k_guid_recovery[16] = {
    0x53, 0x46, 0x53, 0x4F, 0x00, 0x00, 0x00, 0x40,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03
};

static uint8_t guid_role(const uint8_t* guid) {
    if (memcmp(guid, k_guid_esp, 16) == 0) return PART_ROLE_ESP;
    if (memcmp(guid, k_guid_system, 16) == 0) return PART_ROLE_SYSTEM;
    if (memcmp(guid, k_guid_data, 16) == 0) return PART_ROLE_DATA;
    if (memcmp(guid, k_guid_recovery, 16) == 0) return PART_ROLE_RECOVERY;
    return 0xFF;
}

static void guid_text(const uint8_t* g, char* out) {
    static const char* hex = "0123456789ABCDEF";
    int pos = 0;
    for (int i = 3; i >= 0; i--) { out[pos++] = hex[g[i] >> 4]; out[pos++] = hex[g[i] & 15]; }
    out[pos++] = '-';
    for (int i = 5; i >= 4; i--) { out[pos++] = hex[g[i] >> 4]; out[pos++] = hex[g[i] & 15]; }
    out[pos++] = '-';
    for (int i = 7; i >= 6; i--) { out[pos++] = hex[g[i] >> 4]; out[pos++] = hex[g[i] & 15]; }
    out[pos++] = '-';
    for (int i = 8; i < 10; i++) { out[pos++] = hex[g[i] >> 4]; out[pos++] = hex[g[i] & 15]; }
    out[pos++] = '-';
    for (int i = 10; i < 16; i++) { out[pos++] = hex[g[i] >> 4]; out[pos++] = hex[g[i] & 15]; }
    out[pos] = 0;
}

static int gpt_parse_header(const uint8_t* hdr, uint32_t* num, uint32_t* size,
                            uint64_t* entries_lba, uint32_t* entries_crc) {
    if (memcmp(hdr, "EFI PART", 8) != 0) return -1;
    uint32_t hsz = (uint32_t)hdr[12] | ((uint32_t)hdr[13] << 8) |
                   ((uint32_t)hdr[14] << 16) | ((uint32_t)hdr[15] << 24);
    if (hsz < 92 || hsz > 512) return -1;
    uint8_t tmp[512];
    memcpy(tmp, hdr, hsz);
    uint32_t saved = (uint32_t)tmp[16] | ((uint32_t)tmp[17] << 8) |
                     ((uint32_t)tmp[18] << 16) | ((uint32_t)tmp[19] << 24);
    memset(tmp + 16, 0, 4);
    if (crc32_ieee(tmp, hsz) != saved) return -1;
    *entries_lba = (uint64_t)hdr[72] | ((uint64_t)hdr[73] << 8) |
                   ((uint64_t)hdr[74] << 16) | ((uint64_t)hdr[75] << 24) |
                   ((uint64_t)hdr[76] << 32) | ((uint64_t)hdr[77] << 40) |
                   ((uint64_t)hdr[78] << 48) | ((uint64_t)hdr[79] << 56);
    *num = (uint32_t)hdr[80] | ((uint32_t)hdr[81] << 8) |
           ((uint32_t)hdr[82] << 16) | ((uint32_t)hdr[83] << 24);
    *size = (uint32_t)hdr[84] | ((uint32_t)hdr[85] << 8) |
            ((uint32_t)hdr[86] << 16) | ((uint32_t)hdr[87] << 24);
    *entries_crc = (uint32_t)hdr[88] | ((uint32_t)hdr[89] << 8) |
                   ((uint32_t)hdr[90] << 16) | ((uint32_t)hdr[91] << 24);
    if (*num == 0 || *num > PART_MAX_ENTRIES || *size < 128 || *size > 512) return -1;
    return 0;
}

static int gpt_read(blkdev_t* disk, uint64_t header_lba, part_table_t* out) {
    uint8_t hdr[PART_SECTOR];
    if (blkdev_read(disk, header_lba, 1, hdr) != 0) return -5;
    uint32_t num = 0, size = 0, entries_crc = 0;
    uint64_t entries_lba = 0;
    if (gpt_parse_header(hdr, &num, &size, &entries_lba, &entries_crc) != 0) return -1;
    uint32_t total = num * size;
    if (total > 128u * 512u) return -1;
    static uint8_t entries[128 * 512];
    if (blkdev_read(disk, entries_lba, (total + 511) / 512, entries) != 0) return -5;
    if (crc32_ieee(entries, total) != entries_crc) return -1;
    int count = 0;
    for (uint32_t i = 0; i < num; i++) {
        const uint8_t* e = entries + i * size;
        int empty = 1;
        for (int k = 0; k < 16; k++) if (e[k]) { empty = 0; break; }
        if (empty) continue;
        part_entry_t* pe = &out->entries[count];
        memset(pe, 0, sizeof *pe);
        pe->start_lba = (uint64_t)e[32] | ((uint64_t)e[33] << 8) |
                        ((uint64_t)e[34] << 16) | ((uint64_t)e[35] << 24) |
                        ((uint64_t)e[36] << 32) | ((uint64_t)e[37] << 40) |
                        ((uint64_t)e[38] << 48) | ((uint64_t)e[39] << 56);
        uint64_t last = (uint64_t)e[40] | ((uint64_t)e[41] << 8) |
                        ((uint64_t)e[42] << 16) | ((uint64_t)e[43] << 24) |
                        ((uint64_t)e[44] << 32) | ((uint64_t)e[45] << 40) |
                        ((uint64_t)e[46] << 48) | ((uint64_t)e[47] << 56);
        if (last < pe->start_lba) continue;
        pe->sectors = last - pe->start_lba + 1;
        pe->role = guid_role(e);
        guid_text(e, pe->guid);
        pe->type = 0xEF;
        pe->valid = 1;
        count++;
    }
    out->count = count;
    return 0;
}

static int mbr_entry(blkdev_t* disk, uint64_t lba, int slot, part_entry_t* out) {
    uint8_t sec[PART_SECTOR];
    if (blkdev_read(disk, lba, 1, sec) != 0) return -5;
    if (sec[510] != 0x55 || sec[511] != 0xAA) return -1;
    const uint8_t* e = sec + 446 + slot * 16;
    uint8_t type = e[4];
    uint32_t start = (uint32_t)e[8] | ((uint32_t)e[9] << 8) |
                     ((uint32_t)e[10] << 16) | ((uint32_t)e[11] << 24);
    uint32_t size = (uint32_t)e[12] | ((uint32_t)e[13] << 8) |
                    ((uint32_t)e[14] << 16) | ((uint32_t)e[15] << 24);
    if (type == 0 || size == 0) return 1;
    uint64_t cap = blkdev_capacity(disk);
    if (start >= cap || size > cap - start) return 1;
    memset(out, 0, sizeof *out);
    out->type = type;
    out->start_lba = start;
    out->sectors = size;
    out->role = type == 0xEF ? PART_ROLE_ESP : 0xFF;
    out->valid = 1;
    return 0;
}

static int mbr_read(blkdev_t* disk, part_table_t* out) {
    int count = 0;
    for (int slot = 0; slot < 4; slot++) {
        part_entry_t pe;
        int rc = mbr_entry(disk, 0, slot, &pe);
        if (rc < 0) return rc;
        if (rc > 0) continue;
        if (pe.type == 0x05 || pe.type == 0x0F) continue;   /* 扩展链在下面处理 */
        out->entries[count++] = pe;
    }
    /* 扩展链: 防环 + 最多 128 项 */
    uint64_t visited[PART_MAX_ENTRIES];
    int visited_n = 0;
    for (int slot = 0; slot < 4; slot++) {
        part_entry_t ext;
        int rc = mbr_entry(disk, 0, slot, &ext);
        if (rc != 0) continue;
        if (ext.type != 0x05 && ext.type != 0x0F) continue;
        uint64_t ebr = ext.start_lba;
        while (ebr && visited_n < PART_MAX_ENTRIES) {
            int seen = 0;
            for (int k = 0; k < visited_n; k++) if (visited[k] == ebr) seen = 1;
            if (seen) break;
            visited[visited_n++] = ebr;
            part_entry_t logical;
            if (mbr_entry(disk, ebr, 0, &logical) != 0) break;
            if (logical.type == 0x05 || logical.type == 0x0F) {
                ebr = logical.start_lba;
                continue;
            }
            if (count < PART_MAX_ENTRIES) out->entries[count++] = logical;
            part_entry_t next;
            if (mbr_entry(disk, ebr, 1, &next) != 0) break;
            if (next.type != 0x05 && next.type != 0x0F) break;
            ebr = next.start_lba;
        }
    }
    out->count = count;
    return 0;
}

int part_probe(blkdev_t* disk, part_table_t* out) {
    if (!disk || !out) return -22;
    memset(out, 0, sizeof *out);
    uint8_t mbr[PART_SECTOR];
    if (blkdev_read(disk, 0, 1, mbr) != 0) return -5;
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) {
        out->mode = PART_MODE_RAW;
        out->count = 1;
        memset(&out->entries[0], 0, sizeof(part_entry_t));
        out->entries[0].start_lba = 0;
        out->entries[0].sectors = blkdev_capacity(disk);
        out->entries[0].valid = 1;
        return 0;
    }
    if (mbr[0x1C2] == 0xEE) {
        out->mode = PART_MODE_GPT;
        if (gpt_read(disk, 1, out) == 0) return 0;
        uint64_t cap = blkdev_capacity(disk);
        if (cap > 1 && gpt_read(disk, cap - 1, out) == 0) {
            out->used_backup = 1;
            return 0;
        }
        out->mode = PART_MODE_RAW;
        out->count = 1;
        out->entries[0].start_lba = 0;
        out->entries[0].sectors = cap;
        out->entries[0].valid = 1;
        return -5;
    }
    out->mode = PART_MODE_MBR;
    return mbr_read(disk, out);
}

typedef struct {
    blkdev_t* parent;
    uint64_t  start;
    uint64_t  sectors;
} part_sub_t;

static int sub_read(blkdev_t* dev, uint64_t lba, uint32_t count, void* buf) {
    part_sub_t* s = (part_sub_t*)dev->priv;
    if (lba + count > s->sectors) return -22;
    return blkdev_read(s->parent, s->start + lba, count, buf);
}

static int sub_write(blkdev_t* dev, uint64_t lba, uint32_t count, const void* buf) {
    part_sub_t* s = (part_sub_t*)dev->priv;
    if (lba + count > s->sectors) return -22;
    return blkdev_write(s->parent, s->start + lba, count, buf);
}

static uint64_t sub_capacity(blkdev_t* dev) { return ((part_sub_t*)dev->priv)->sectors; }
static int sub_state(blkdev_t* dev) { return blkdev_state(((part_sub_t*)dev->priv)->parent); }
static const blkdev_ops_t k_sub_ops = { sub_read, sub_write, 0, sub_capacity, sub_state };

int part_open(blkdev_t* disk, int index, blkdev_t* out) {
    if (!disk || !out || index < 0) return -22;
    part_table_t table;
    int rc = part_probe(disk, &table);
    if (rc != 0) return rc;
    if (index >= table.count) return -22;
    static part_sub_t subs[PART_MAX_ENTRIES];
    part_sub_t* s = &subs[index];
    s->parent = disk;
    s->start = table.entries[index].start_lba;
    s->sectors = table.entries[index].sectors;
    memset(out, 0, sizeof *out);
    out->ops = &k_sub_ops;
    out->priv = s;
    out->sector_size = PART_SECTOR;
    out->capacity_sectors = s->sectors;
    const char* name = "part";
    int i = 0;
    while (name[i] && i < (int)sizeof(out->name) - 2) { out->name[i] = name[i]; i++; }
    out->name[i] = (char)('0' + index);
    out->name[i + 1] = 0;
    return 0;
}

int part_selftest(void) {
    blkdev_t* disk = blkdev_ata();
    if (!disk) {
        serial_debug_puts("[degrade] feature=part reason=noata\r\n");
        return -19;
    }
    int rc = part_probe(disk, &g_table);
    if (rc != 0) {
        serial_debug_puts("[degrade] feature=part reason=probe\r\n");
        return rc;
    }
    serial_debug_puts("[part] mode=");
    serial_debug_puts(g_table.mode == PART_MODE_GPT ? "gpt" :
                      g_table.mode == PART_MODE_MBR ? "mbr" : "raw");
    serial_debug_puts(" count=");
    serial_debug_putc((char)('0' + (g_table.count > 9 ? 9 : g_table.count)));
    if (g_table.used_backup) serial_debug_puts(" backup=1");
    serial_debug_puts("\r\n");
    return 0;
}
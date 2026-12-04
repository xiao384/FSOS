// filesys.c - FSOS 扁平文件区实现 (支持子目录/文件夹)
//
// 目录项结构 (与 MicroPython 端口原实现逐字节兼容, 仅新增 type 字段):
//   { char name[24]; uint32_t lba; uint16_t nsec; uint8_t used; uint8_t type; }
// (24+4+2+1+1 = 32 字节 -> 64 项恰等于 FS_DIR_SECS*512 = 4 扇区)
// 旧磁盘项 type 字段为 padding 0, 读作 FS_TYPE_FILE, 向上兼容。
//
// 目录是一块 FS_DIR_SECS 扇区的"目录项数组", 根目录在 LBA_FS_DIR, 子目录的
// 目录块分配在数据区内 (同文件共享同一数据池, 全局高水位分配, 可嵌套)。
//   - 文件项: lba 指向数据, 占 FS_FILE_SECS 扇区 (16KB)
//   - 目录项: lba 指向子目录块, 占 FS_DIR_SECS 扇区 (2KB)
#include "filesys.h"
#include "layout.h"
#include "ata.h"
#include <stdint.h>

#define FS_DIR_LBA   LBA_FS_DIR
#define FS_DATA_LBA  LBA_FS_DATA

typedef struct {
    char     name[FS_NAME_SZ];
    uint32_t lba;
    uint16_t nsec;
    uint8_t  used;
    uint8_t  type;    // FS_TYPE_FILE / FS_TYPE_DIR
} fs_entry_t;

// 三块缓冲互不重叠: g_dir=根缓存, g_tbuf=正在编辑的目录, g_scan=分配扫描用
static uint8_t g_dir[FS_DIR_SECS * 512];
static int     g_dir_loaded = 0;
static uint8_t g_tbuf[FS_DIR_SECS * 512];
static uint8_t g_scan[FS_DIR_SECS * 512];
static char g_io[FS_MAX_SIZE];        // 单文件 I/O 缓冲 (16KB, 静态避免压栈)
static uint8_t g_copy[FS_MAX_SIZE];   // 保留复制源，扫描/读回使用独立缓冲
static uint8_t g_used[(FS_DATA_SECS + 7) / 8];
static uint32_t g_dirs[FS_DATA_SECS / FS_DIR_SECS + 1];
static int g_dir_count;

// ---- 最小字符串/内存助手 (内核 -ffreestanding, 不依赖 libc 声明) ----
static int fs_strlen(const char* s) { int n = 0; while (s && s[n]) n++; return n; }
static int fs_strcmp(const char* a, const char* b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
static void fs_ncpy(char* d, const char* s, int n) {   // 拷贝并补 NUL
    int i = 0;
    for (; i < n - 1 && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
}
static void fs_zero(void* p, int n) {
    unsigned char* q = (unsigned char*)p; while (n--) *q++ = 0;
}
static void fs_mmove(void* d, const void* s, int n) {   // 支持重叠的字节搬移
    unsigned char* dd = (unsigned char*)d;
    const unsigned char* ss = (const unsigned char*)s;
    if (dd < ss) { while (n--) *dd++ = *ss++; }
    else { dd += n; ss += n; while (n--) *--dd = *--ss; }
}

// 单个目录项占用的扇区跨度 (文件/目录不同)
static int span_of(const fs_entry_t* e) {
    return (e->type == FS_TYPE_DIR) ? FS_DIR_SECS : FS_FILE_SECS;
}

static int valid_extent(uint32_t lba, uint32_t span) {
    return span && span <= FS_DATA_SECS && lba >= FS_DATA_LBA &&
           lba - FS_DATA_LBA <= FS_DATA_SECS - span;
}
static int valid_entry(const fs_entry_t* e) {
    if (!e->used) return 1;
    if (e->type != FS_TYPE_FILE && e->type != FS_TYPE_DIR) return 0;
    int n = 0;
    while (n < FS_NAME_SZ && e->name[n]) n++;
    if (!n || n == FS_NAME_SZ) return 0;
    if (e->nsec > (uint16_t)span_of(e)) return 0;
    return valid_extent(e->lba, (uint32_t)span_of(e));
}
static int load_dir_buf(uint32_t lba, uint8_t* buf) {
    if (lba != FS_DIR_LBA && !valid_extent(lba, FS_DIR_SECS)) return -2;
    if (ata_read_sectors(lba, FS_DIR_SECS, buf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)buf;
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (!valid_entry(&d[i])) return -2;
    return 0;
}
static fs_entry_t* root_dir(void) {
    if (!g_dir_loaded) {
        if (load_dir_buf(FS_DIR_LBA, g_dir) != 0) return 0;
        g_dir_loaded = 1;
    }
    return (fs_entry_t*)g_dir;
}
static void root_flush(void) { ata_write_sectors(FS_DIR_LBA, FS_DIR_SECS, g_dir); }
static int save_dir_buf(uint32_t lba, const uint8_t* buf) {
    // 即使失败也可能已部分落盘，不允许继续使用旧的根目录缓存。
    if (lba == FS_DIR_LBA) g_dir_loaded = 0;
    return ata_write_sectors(lba, FS_DIR_SECS, buf) == 0 ? 0 : -2;
}

// 有界广度遍历：每个已占用扇区只能出现一次。重复目录（含循环）、
// 文件重叠、坏元数据及读盘失败均终止扫描，绝不按不完整目录继续分配。
static int scan_tree(uint32_t wanted, uint32_t* high, int* entries, int* sectors) {
    uint32_t hi = FS_DATA_LBA;
    int head = 0, tail = 1, found = 0, ue = 0, us = 0;
    g_dir_count = 0;
    fs_zero(g_used, sizeof(g_used));
    g_dirs[0] = FS_DIR_LBA;
    while (head < tail) {
        uint32_t dir = g_dirs[head++];
        if (dir == wanted) found = 1;
        if (load_dir_buf(dir, g_scan) != 0) return -2;
        fs_entry_t* d = (fs_entry_t*)g_scan;
        for (int i = 0; i < FS_MAX_FILES; i++) {
            if (!d[i].used) continue;
            uint32_t span = (uint32_t)span_of(&d[i]);
            uint32_t start = d[i].lba - FS_DATA_LBA;
            for (uint32_t j = start; j < start + span; j++) {
                uint8_t mask = (uint8_t)(1u << (j & 7));
                if (g_used[j >> 3] & mask) return -2;
                g_used[j >> 3] |= mask;
            }
            uint32_t end = d[i].lba + span;
            if (end > hi) hi = end;
            ue++;
            us += d[i].type == FS_TYPE_DIR ? FS_DIR_SECS : (d[i].nsec ? d[i].nsec : 1);
            if (d[i].type == FS_TYPE_DIR) {
                if (tail >= (int)(sizeof(g_dirs) / sizeof(g_dirs[0]))) return -2;
                g_dirs[tail++] = d[i].lba;
            }
        }
    }
    if (!found) return -2;
    g_dir_count = tail;
    if (high) *high = hi;
    if (entries) *entries = ue;
    if (sectors) *sectors = us;
    return 0;
}

// P0A.1: 候选区间 [lba, lba+span) 是否全部空闲。
// g_used 由 scan_tree 全树填充；此校验防御"高水位与位图不同步"（如旧实现遗留重叠）。
static int range_is_free(uint32_t lba, uint32_t span) {
    if (lba < FS_DATA_LBA || span == 0) return 0;
    uint32_t start = lba - FS_DATA_LBA;
    if (start + span > FS_DATA_SECS) return 0;
    for (uint32_t j = start; j < start + span; j++) {
        uint8_t mask = (uint8_t)(1u << (j & 7));
        if (g_used[j >> 3] & mask) return 0;
    }
    return 1;
}

// 仍沿用原有高水位布局，不改盘格式、不移动已有文件。
static int fs_alloc_lba(int span, uint32_t dir_lba, uint32_t* lba) {
    uint32_t hi;
    if (span <= 0 || span > FS_DATA_SECS) return -1;
    // A01 核心修复: 必须从根做全树扫描。若只扫 dir_lba 子树, 子目录分配看到的
    // 高水位不含其他分支的文件, 新文件会与那些文件重叠 (审计缺陷 A01)。
    if (scan_tree(FS_DIR_LBA, &hi, 0, 0) != 0) return -2;
    // 目标目录必须在本文件系统全树中可达 (防止向任意 LBA 写入)。
    int dir_found = 0;
    for (int i = 0; i < g_dir_count; i++)
        if (g_dirs[i] == dir_lba) { dir_found = 1; break; }
    if (!dir_found) return -2;
    if (hi - FS_DATA_LBA > FS_DATA_SECS - (uint32_t)span) return -4;
    // P0A.1: 候选区间必须显式空闲, 否则视为树不一致, 拒绝分配。
    if (!range_is_free(hi, (uint32_t)span)) return -2;
    *lba = hi;
    return 0;
}

static fs_entry_t* find_in(fs_entry_t* d, const char* name) {
    if (!name) return 0;
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (d[i].used && fs_strcmp(d[i].name, name) == 0) return &d[i];
    return 0;
}

void fs_init(void) { g_dir_loaded = load_dir_buf(FS_DIR_LBA, g_dir) == 0; }

int fs_count(void) {
    fs_entry_t* d = root_dir();
    if (!d) return -2;
    int n = 0;
    for (int i = 0; i < FS_MAX_FILES; i++) if (d[i].used) n++;
    return n;
}

int fs_list(char names[][FS_NAME_SZ], int max) {
    return fs_list_in(FS_DIR_LBA, names, 0, max);
}

// ---- 针对某个目录块的操作 ----
int fs_list_in(uint32_t dir_lba, char names[][FS_NAME_SZ], uint8_t types[], int max) {
    if (!names || max < 0) return -1;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    int n = 0;
    for (int i = 0; i < FS_MAX_FILES && n < max; i++) {
        if (d[i].used) {
            fs_ncpy(names[n], d[i].name, FS_NAME_SZ);
            if (types) types[n] = d[i].type;
            n++;
        }
    }
    return n;
}

static int read_data(uint32_t lba, uint16_t nsec, char* buf, int cap) {
    if (nsec == 0) nsec = 1;
    if (nsec > FS_FILE_SECS) nsec = FS_FILE_SECS;
    fs_zero(g_io, FS_MAX_SIZE);
    if (ata_read_sectors(lba, (uint8_t)nsec, g_io) != 0) return -2;
    int len = 0;
    while (len < FS_MAX_SIZE && g_io[len]) len++;
    if (len > cap - 1) len = cap - 1;
    for (int i = 0; i < len; i++) buf[i] = (char)g_io[i];
    buf[len] = 0;
    return len;
}

int fs_read(const char* name, char* buf, int cap) {
    return fs_read_in(FS_DIR_LBA, name, buf, cap);
}
int fs_read_in(uint32_t dir_lba, const char* name, char* buf, int cap) {
    if (!buf || cap <= 0) return -1;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* e = find_in((fs_entry_t*)g_tbuf, name);
    if (!e || e->type == FS_TYPE_DIR) return -1;   // 目录不可当作文件读
    return read_data(e->lba, e->nsec, buf, cap);
}

int fs_write(const char* name, const char* data) {
    return fs_write_in(FS_DIR_LBA, name, data);
}
int fs_write_in(uint32_t dir_lba, const char* name, const char* data) {
    if (!name || !name[0] || fs_strlen(name) >= FS_NAME_SZ) return -1;
    int len = fs_strlen(data ? data : "");
    if (len > FS_MAX_SIZE) len = FS_MAX_SIZE;

    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    fs_entry_t* e = find_in(d, name);
    if (!e) {
        for (int i = 0; i < FS_MAX_FILES; i++)
            if (!d[i].used) { e = &d[i]; break; }
        if (!e) return -3;                              // 目录项已满
        uint32_t lba;
        int rc = fs_alloc_lba(FS_FILE_SECS, dir_lba, &lba);
        if (rc != 0) return rc;
        fs_ncpy(e->name, name, FS_NAME_SZ);
        e->lba = lba;
        e->nsec = 0;
        e->type = FS_TYPE_FILE;
        e->used = 1;
    } else if (e->type == FS_TYPE_DIR) {
        return -1;                                      // 同名目录, 拒绝覆盖
    } else {
        // P0A.2: 覆盖已有文件前校验全树一致性; 树已损坏(重叠/循环/坏元数据)则拒绝写,
        // 避免覆盖写进一步破坏共享扇区 (fail-closed, spec FR-A01-3/5)。
        uint32_t tree_hi;
        if (scan_tree(FS_DIR_LBA, &tree_hi, 0, 0) != 0) return -2;
    }
    int nsec = (len + 511) / 512;
    if (nsec < 1) nsec = 1;
    if (nsec > FS_FILE_SECS) nsec = FS_FILE_SECS;
    fs_zero(g_io, FS_MAX_SIZE);
    for (int i = 0; i < len; i++) g_io[i] = (uint8_t)data[i];
    if (ata_write_sectors(e->lba, (uint8_t)nsec, g_io) != 0) return -2;
    e->nsec = (uint16_t)nsec;
    return save_dir_buf(dir_lba, g_tbuf);
}

// 统一读取: 自动判别 "二进制(4 字节长度前缀)" 与 "文本(无前缀, NUL 终止)" 两种落盘格式。
// 判别依据: 前缀值合理且数据末尾有 NUL → 二进制; 否则按文本处理。
int fs_read_any(const char* name, char* buf, int cap) {
    return fs_read_any_in(FS_DIR_LBA, name, buf, cap);
}
int fs_read_any_in(uint32_t dir_lba, const char* name, char* buf, int cap) {
    if (!buf || cap <= 0 || !name) return -1;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* e = find_in((fs_entry_t*)g_tbuf, name);
    if (!e || e->type == FS_TYPE_DIR) return -1;
    uint16_t nsec = e->nsec ? e->nsec : 1;
    if (nsec > FS_FILE_SECS) nsec = FS_FILE_SECS;
    int raw = nsec * 512; if (raw > FS_MAX_SIZE) raw = FS_MAX_SIZE;
    fs_zero(g_io, FS_MAX_SIZE);
    if (ata_read_sectors(e->lba, (uint8_t)nsec, g_io) != 0) return -2;
    uint32_t blen = (uint32_t)(uint8_t)g_io[0] | ((uint32_t)(uint8_t)g_io[1] << 8) |
                    ((uint32_t)(uint8_t)g_io[2] << 16) | ((uint32_t)(uint8_t)g_io[3] << 24);
    int off = 0, len = 0;
    if (blen > 0 && blen <= (uint32_t)raw - 4 &&
        (blen + 4 == (uint32_t)raw || g_io[4 + blen] == 0)) { off = 4; len = (int)blen; }
    else { while (len < raw && g_io[len]) len++; }
    if (len > cap - 1) len = cap - 1;
    for (int i = 0; i < len; i++) buf[i] = (char)g_io[off + i];
    buf[len] = 0;
    return len;
}

int fs_read_bin(const char* name, char* buf, int cap) {
    return fs_read_any_in(FS_DIR_LBA, name, buf, cap);
}
int fs_read_bin_in(uint32_t dir_lba, const char* name, char* buf, int cap) {
    return fs_read_any_in(dir_lba, name, buf, cap);
}

int fs_write_bin(const char* name, const char* data, int len) {
    return fs_write_bin_in(FS_DIR_LBA, name, data, len);
}
int fs_write_bin_in(uint32_t dir_lba, const char* name, const char* data, int len) {
    if (!name || !name[0] || fs_strlen(name) >= FS_NAME_SZ || !data ||
        len < 0 || len > FS_MAX_SIZE - 4) return -1;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    fs_entry_t* e = find_in(d, name);
    if (!e) {
        for (int i = 0; i < FS_MAX_FILES; i++)
            if (!d[i].used) { e = &d[i]; break; }
        if (!e) return -3;                                // 目录项已满
        uint32_t lba;
        int rc = fs_alloc_lba(FS_FILE_SECS, dir_lba, &lba);
        if (rc != 0) return rc;
        fs_ncpy(e->name, name, FS_NAME_SZ);
        e->lba = lba;
        e->nsec = 0;
        e->type = FS_TYPE_FILE;
        e->used = 1;
    } else if (e->type == FS_TYPE_DIR) {
        return -1;                                         // 同名目录, 拒绝覆盖
    } else {
        // P0A.2: 覆盖已有二进制文件前校验全树一致性 (fail-closed)
        uint32_t tree_hi;
        if (scan_tree(FS_DIR_LBA, &tree_hi, 0, 0) != 0) return -2;
    }
    int nsec = (len + 4 + 511) / 512;
    if (nsec < 1) nsec = 1;
    if (nsec > FS_FILE_SECS) nsec = FS_FILE_SECS;
    fs_zero(g_io, FS_MAX_SIZE);
    g_io[0] = (uint8_t)(len & 0xFF);
    g_io[1] = (uint8_t)((len >> 8) & 0xFF);
    g_io[2] = (uint8_t)((len >> 16) & 0xFF);
    g_io[3] = (uint8_t)((len >> 24) & 0xFF);
    for (int i = 0; i < len; i++) g_io[4 + i] = (uint8_t)data[i];
    if (ata_write_sectors(e->lba, (uint8_t)nsec, g_io) != 0) return -2;
    e->nsec = (uint16_t)nsec;
    return save_dir_buf(dir_lba, g_tbuf);
}

// 按磁盘表示精确复制，既不猜测文本/二进制，也不截断嵌入 NUL 的内容。
// 目标必须不存在；目标数据和目录项读回一致后才允许调用者删除源文件。
int fs_copy_in(uint32_t src_dir, const char* src_name, uint32_t dst_dir, const char* dst_name) {
    if (!src_name || !dst_name || !dst_name[0] || fs_strlen(dst_name) >= FS_NAME_SZ) return -1;
    if (load_dir_buf(src_dir, g_tbuf) != 0) return -2;
    fs_entry_t* source = find_in((fs_entry_t*)g_tbuf, src_name);
    if (!source || source->type != FS_TYPE_FILE) return -1;
    fs_entry_t copy = *source;
    if (load_dir_buf(dst_dir, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    if (find_in(d, dst_name)) return -3;
    fs_entry_t* target = 0;
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (!d[i].used) { target = &d[i]; break; }
    if (!target) return -3;
    uint32_t lba;
    int rc = fs_alloc_lba(FS_FILE_SECS, dst_dir, &lba);
    if (rc != 0) return rc;
    // 源目录也必须是此文件系统可达目录，防止任意数据被当作目录复制。
    int source_found = 0;
    for (int i = 0; i < g_dir_count; i++) {
        if (g_dirs[i] == src_dir) { source_found = 1; break; }
    }
    if (!source_found) return -2;
    uint8_t nsec = (uint8_t)(copy.nsec ? copy.nsec : 1);
    if (ata_read_sectors(copy.lba, nsec, g_copy) != 0) return -2;
    if (ata_write_sectors(lba, nsec, g_copy) != 0) return -2;
    if (ata_read_sectors(lba, nsec, g_io) != 0) return -2;
    for (int i = 0; i < nsec * 512; i++)
        if (g_copy[i] != (uint8_t)g_io[i]) return -2;
    copy.lba = lba;
    fs_ncpy(copy.name, dst_name, FS_NAME_SZ);
    *target = copy;
    if (save_dir_buf(dst_dir, g_tbuf) != 0) return -2;
    if (load_dir_buf(dst_dir, g_scan) != 0) return -2;
    for (int i = 0; i < FS_DIR_SECS * 512; i++)
        if (g_scan[i] != g_tbuf[i]) return -2;
    return 0;
}

int fs_remove(const char* name) { return fs_remove_in(FS_DIR_LBA, name); }
int fs_remove_in(uint32_t dir_lba, const char* name) {
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* e = find_in((fs_entry_t*)g_tbuf, name);
    if (!e || e->type == FS_TYPE_DIR) return -1;
    e->used = 0;
    e->nsec = 0;
    return save_dir_buf(dir_lba, g_tbuf);
}

int fs_rename(const char* old, const char* new) { return fs_rename_in(FS_DIR_LBA, old, new); }
int fs_rename_in(uint32_t dir_lba, const char* old, const char* new) {
    if (!old || !new || !old[0] || !new[0] || fs_strlen(new) >= FS_NAME_SZ) return -1;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    fs_entry_t* e = find_in(d, old);
    if (!e) return -1;
    if (find_in(d, new)) return -3;                // 目标名已存在
    fs_ncpy(e->name, new, FS_NAME_SZ);
    return save_dir_buf(dir_lba, g_tbuf);
}

int fs_size(const char* name) { return fs_size_in(FS_DIR_LBA, name); }
int fs_size_in(uint32_t dir_lba, const char* name) {
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* e = find_in((fs_entry_t*)g_tbuf, name);
    if (!e) return -1;
    if (e->type == FS_TYPE_DIR) return 0;               // 目录无字节大小
    uint16_t nsec = e->nsec ? e->nsec : 1;
    if (nsec > FS_FILE_SECS) nsec = FS_FILE_SECS;
    int cap = nsec * 512;
    if (cap > FS_MAX_SIZE) cap = FS_MAX_SIZE;
    fs_zero(g_io, FS_MAX_SIZE);
    if (ata_read_sectors(e->lba, (uint8_t)nsec, g_io) != 0) return -1;
    // 二进制文件: 首 4 字节为长度前缀 (fs_write_bin 写入)
    uint32_t blen = (uint32_t)(uint8_t)g_io[0] | ((uint32_t)(uint8_t)g_io[1] << 8) |
                    ((uint32_t)(uint8_t)g_io[2] << 16) | ((uint32_t)(uint8_t)g_io[3] << 24);
    if (blen > 0 && blen <= (uint32_t)cap - 4 &&
        (blen + 4 == (uint32_t)cap || g_io[4 + blen] == 0)) return (int)blen;
    // 回退: 文本文件 (NUL 终止)
    int len = 0;
    while (len < cap && g_io[len]) len++;
    return len;
}

int fs_stats(int* used_entries, int* used_sectors) {
    return fs_stats_in(FS_DIR_LBA, used_entries, used_sectors);
}
int fs_stats_in(uint32_t dir_lba, int* used_entries, int* used_sectors) {
    if (used_entries) *used_entries = 0;
    if (used_sectors) *used_sectors = 0;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    int ue = 0, us = 0;
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (d[i].used) { ue++; us += d[i].nsec ? d[i].nsec : 1; }
    if (used_entries) *used_entries = ue;
    if (used_sectors) *used_sectors = us;
    return ue;
}

int fs_stats_total(int* used_entries, int* used_sectors) {
    int ue = 0, us = 0;
    int rc = scan_tree(FS_DIR_LBA, 0, &ue, &us);
    if (used_entries) *used_entries = ue;
    if (used_sectors) *used_sectors = us;
    return rc == 0 ? ue : rc;
}

int fs_mkdir(uint32_t dir_lba, const char* name) {
    if (!name || !name[0]) return -1;
    if (fs_strlen(name) >= FS_NAME_SZ) return -1;
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* d = (fs_entry_t*)g_tbuf;
    if (find_in(d, name)) return -1;                     // 重名
    fs_entry_t* e = 0;
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (!d[i].used) { e = &d[i]; break; }
    if (!e) return -3;                                   // 目录项已满
    uint32_t lba;
    int rc = fs_alloc_lba(FS_DIR_SECS, dir_lba, &lba);
    if (rc != 0) return rc;
    // 清零新目录块
    fs_zero(g_scan, FS_DIR_SECS * 512);
    if (ata_write_sectors(lba, FS_DIR_SECS, g_scan) != 0) return -2;
    fs_ncpy(e->name, name, FS_NAME_SZ);
    e->lba = lba;
    e->nsec = FS_DIR_SECS;
    e->type = FS_TYPE_DIR;
    e->used = 1;
    return save_dir_buf(dir_lba, g_tbuf);
}

int fs_rmdir(uint32_t dir_lba, const char* name) {
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return -2;
    fs_entry_t* e = find_in((fs_entry_t*)g_tbuf, name);
    if (!e || e->type != FS_TYPE_DIR) return -1;
    if (load_dir_buf(e->lba, g_scan) != 0) return -2;
    fs_entry_t* sd = (fs_entry_t*)g_scan;
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (sd[i].used) return -2;                       // 非空, 拒绝删除
    e->used = 0;
    e->nsec = 0;
    return save_dir_buf(dir_lba, g_tbuf);
}

uint32_t fs_subdir_lba(uint32_t dir_lba, const char* name) {
    if (load_dir_buf(dir_lba, g_tbuf) != 0) return 0;
    fs_entry_t* e = find_in((fs_entry_t*)g_tbuf, name);
    if (!e || e->type != FS_TYPE_DIR) return 0;
    return e->lba;
}

void fs_format(void) {
    fs_zero(g_dir, FS_DIR_SECS * 512);
    g_dir_loaded = 1;
    root_flush();
}

// 供编辑器做 buf 内插入/删除 (与文件无关, 放这里是因为两处都要用同一套助手)
void fs_buf_move(void* d, const void* s, int n) { fs_mmove(d, s, n); }

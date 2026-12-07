// linux_blob.c - ELF 来源抽象层实现 (chrome_browser_complete T1.1)
//
// 读取优先级: 磁盘原始区清单 (无大小限制) → VFS 回退 (<= FS_MAX_SIZE)。
// freestanding 约束: 手写小端读取与字符串比较, 不依赖 libc。
#include "linux_blob.h"
#include "ata.h"
#include "layout.h"
#include "syslog.h"

#define LINUX_BLOB_ATA_MAX_SECS 127     // ata_read_sectors 单次扇区上限
#define LINUX_BLOB_WIN_SECS     64      // 批量读窗口 (扇区): 8KB->32KB, 减少 ATA 命令数

static linux_blob_manifest_t g_manifest = {0, 0, {{0}}};
static uint8_t g_blob_win[LINUX_BLOB_WIN_SECS * 512];

static uint64_t rd_u64(const uint8_t* p) {
    return (uint64_t)p[0]        | ((uint64_t)p[1] << 8)  | ((uint64_t)p[2] << 16)
         | ((uint64_t)p[3] << 24) | ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40)
         | ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
}
static uint32_t rd_u32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int str_eq(const char* a, const char* b) {
    int i = 0;
    for (; a[i] && b[i]; i++) if (a[i] != b[i]) return 0;
    return a[i] == b[i];
}
static void copy_name(char* dst, const char* src) {
    int i = 0;
    for (; i < VFS_PATH_MAX - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* Only these installed command names alias the bundled BusyBox image.  An
 * unknown /bin program must remain ENOENT: in particular ssh/code must never
 * silently launch BusyBox.  The caller supplies an absolute normalized path. */
static int busybox_path(const char* path) {
    static const char* const dirs[] = { "/bin/", "/sbin/", "/usr/bin/", "/usr/sbin/" };
    static const char* const commands[] = {
        "busybox", "ash", "sh", "[", "[[", "awk", "base64", "basename",
        "cat", "chgrp", "chmod", "chown", "cksum", "clear", "cmp", "comm",
        "cp", "cut", "date", "dd", "df", "diff", "dirname", "du", "echo",
        "egrep", "env", "expand", "expr", "false", "fgrep", "find", "fold",
        "free", "getopt", "grep", "groups", "gunzip", "gzip", "head",
        "hexdump", "hostname", "id", "kill", "killall", "less", "link", "ln",
        "ls", "md5sum", "mkdir", "mkfifo", "mktemp", "more", "mv", "nice",
        "nl", "nohup", "nproc", "od", "paste", "pgrep", "pidof", "pkill",
        "printenv", "printf", "ps", "pwd", "readlink", "realpath", "rev",
        "rm", "rmdir", "sed", "seq", "sha1sum", "sha256sum", "sha512sum",
        "sleep", "sort", "split", "stat", "strings", "stty", "sum", "sync",
        "tac", "tail", "tar", "tee", "test", "time", "timeout", "touch",
        "tr", "true", "truncate", "tty", "uname", "unexpand", "uniq",
        "unlink", "unzip", "uptime", "usleep", "wc", "which", "whoami",
        "xargs", "xxd", "yes", "zcat"
    };
    if (!path) return 0;
    const char* name = 0;
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        unsigned j = 0;
        while (dirs[i][j] && path[j] == dirs[i][j]) j++;
        if (!dirs[i][j]) { name = path + j; break; }
    }
    if (!name || !*name) return 0;
    for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
        if (str_eq(name, commands[i])) return 1;
    return 0;
}

int linux_blob_open_busybox(linux_blob_t* out) {
    if (!out) return -22;
    out->kind = LINUX_BLOB_NONE;
    out->ofd = -1;
    out->size = 0;
    out->lba = 0;
    out->check = 0;
    out->mem = 0;
    copy_name(out->path, "/bin/busybox");
    uint8_t hdr[512];
    if (ata_read_sectors(LBA_BIGBIN_HDR, 1, hdr) != 0) return -5;
    if (hdr[0] != 'F' || hdr[1] != 'S' || hdr[2] != 'B' || hdr[3] != 'I') return -2;
    uint32_t size = rd_u32(hdr + 4);
    /* The next reserved region starts at the Chrome manifest; a corrupt size
     * must not turn adjacent kernel/application data into executable content. */
    uint64_t capacity = (uint64_t)(LBA_CHROME_MANIFEST - LBA_BIGBIN) * 512u;
    if (size < 64 || (uint64_t)size > capacity) return -8;
    if (ata_read_sectors(LBA_BIGBIN, 1, hdr) != 0) return -5;
    if (hdr[0] != 0x7f || hdr[1] != 'E' || hdr[2] != 'L' || hdr[3] != 'F' ||
        hdr[4] != 2 || hdr[5] != 1 || hdr[6] != 1 ||
        (hdr[16] != 2 && hdr[16] != 3) || hdr[17] != 0 ||
        hdr[18] != 62 || hdr[19] != 0 || rd_u32(hdr + 20) != 1 ||
        hdr[52] != 64 || hdr[53] != 0) return -8;
    out->kind = LINUX_BLOB_DISK;
    out->size = size;
    out->lba = LBA_BIGBIN;
    return 0;
}

static void blob_parse_entry(const uint8_t* p, linux_blob_manifest_entry_t* e) {
    int i = 0;
    for (; i < VFS_PATH_MAX - 1 && p[i]; i++) e->name[i] = (char)p[i];
    e->name[i] = 0;
    e->size  = rd_u64(p + 256);
    e->lba   = rd_u32(p + 264);
    e->check = rd_u32(p + 268);
    e->in_use = (e->size > 0 && e->name[0] != 0) ? 1 : 0;
}

int linux_blob_manifest_load(void) {
    uint8_t hdr[512];
    g_manifest.count = 0;
    g_manifest.loaded = 0;
    if (ata_read_sectors(LBA_CHROME_MANIFEST, 1, hdr) != 0) return -1;
    if (hdr[0] != 'F' || hdr[1] != 'S' || hdr[2] != 'C' || hdr[3] != 'H') return -2;
    uint32_t count = rd_u32(hdr + 4);
    if (count > LINUX_BLOB_MANIFEST_MAX) {
        syslog(SYSLOG_WARN, "linux_blob: manifest count %u > max %d, truncating",
               (unsigned)count, LINUX_BLOB_MANIFEST_MAX);
        count = LINUX_BLOB_MANIFEST_MAX;
    }
    g_manifest.count = (int)count;
    g_manifest.loaded = 1;
    for (int i = 0; i < (int)count; i++) {
        uint32_t byte_off = (uint32_t)i * LINUX_BLOB_ENTRY_BYTES;
        uint32_t sec = LBA_CHROME_MANIFEST + 1 + byte_off / 512u;
        int in_sec = (int)(byte_off % 512u);
        uint8_t tmp[1024];
        if (ata_read_sectors(sec, 1, tmp) != 0) { g_manifest.count = 0; g_manifest.loaded = 0; return -5; }
        if (in_sec + LINUX_BLOB_ENTRY_BYTES > 512) {
            if (ata_read_sectors(sec + 1, 1, tmp + 512) != 0) { g_manifest.count = 0; g_manifest.loaded = 0; return -5; }
        }
        blob_parse_entry(tmp + in_sec, &g_manifest.entries[i]);
    }
    return 0;
}

const linux_blob_manifest_t* linux_blob_manifest(void) { return &g_manifest; }

static int manifest_find(const char* path) {
    if (!g_manifest.loaded) linux_blob_manifest_load();
    for (int i = 0; i < g_manifest.count; i++)
        if (g_manifest.entries[i].in_use && str_eq(g_manifest.entries[i].name, path)) return i;
    return -1;
}

int linux_blob_exists(const char* path) {
    if (!path) return 0;
    if (manifest_find(path) >= 0) return 1;
    vfs_stat_t st;
    if (vfs_stat("/", path, &st) == 0) return 1;
    if (busybox_path(path)) {
        linux_blob_t blob;
        if (linux_blob_open_busybox(&blob) == 0) return 1;
    }
    return 0;
}

int linux_blob_open(const char* path, linux_blob_t* out) {
    if (!path || !out) return -22;
    out->kind = LINUX_BLOB_NONE;
    out->ofd = -1;
    out->size = 0;
    out->lba = 0;
    out->check = 0;
    out->mem = 0;
    copy_name(out->path, path);

    int idx = manifest_find(path);
    if (idx >= 0) {
        out->kind = LINUX_BLOB_DISK;
        out->size = g_manifest.entries[idx].size;
        out->lba = g_manifest.entries[idx].lba;
        out->check = g_manifest.entries[idx].check;
        return 0;
    }

    int ofd = vfs_open("/", path, VFS_O_RDONLY, 0);
    if (ofd < 0) {
        /* An installed file (or a genuine permission/I/O error) takes priority
         * over the built-in image.  Only missing names receive the fallback. */
        if (ofd != -2 || !busybox_path(path)) return ofd;
        vfs_stat_t existing;
        if (vfs_stat("/", path, &existing) == 0) return ofd;
        int rc = linux_blob_open_busybox(out);
        copy_name(out->path, path);
        return rc;
    }
    vfs_stat_t st;
    if (vfs_stat("/", path, &st) != 0) { vfs_close(ofd); return -2; }
    out->kind = LINUX_BLOB_VFS;
    out->ofd = ofd;
    out->size = (uint64_t)st.st_size;
    return 0;
}

int linux_blob_stat(const char* path, vfs_stat_t* out) {
    if (!path || !out) return -22;
    linux_blob_t blob;
    int rc = linux_blob_open(path, &blob);
    if (rc < 0) return rc;
    /* Existing VFS metadata must not lose its permissions or file type. */
    if (blob.kind == LINUX_BLOB_VFS) {
        rc = vfs_stat("/", path, out);
        linux_blob_close(&blob);
        return rc;
    }
    uint8_t* p = (uint8_t*)out;
    for (unsigned i = 0; i < sizeof(*out); i++) p[i] = 0;
    uint64_t ino = 1469598103934665603ULL;
    for (unsigned i = 0; path[i]; i++) ino = (ino ^ (uint8_t)path[i]) * 1099511628211ULL;
    out->st_dev = 1;
    out->st_ino = ino;
    out->st_nlink = 1;
    out->st_mode = VFS_S_IFREG | 0555;
    out->st_size = blob.size;
    out->st_blksize = 512;
    out->st_blocks = (blob.size + 511) / 512;
    linux_blob_close(&blob);
    return 0;
}

int linux_blob_read(const linux_blob_t* b, uint64_t off, void* buf, int len) {
    if (!b || !buf || len < 0) return -22;
    if (b->kind == LINUX_BLOB_NONE) return -9;
    if (off >= b->size) return -22;
    uint64_t remain = b->size - off;
    if ((uint64_t)len > remain) len = (int)remain;
    if (len == 0) return 0;

    // S1.7: 内存源直接按偏移拷贝（测试/内嵌使用，与生产读取语义一致）
    if (b->kind == LINUX_BLOB_MEM) {
        if (!b->mem) return -9;
        const uint8_t* src = b->mem + off;
        uint8_t* dst = (uint8_t*)buf;
        for (int i = 0; i < len; i++) dst[i] = src[i];
        return len;
    }

    if (b->kind == LINUX_BLOB_VFS) {
        if (b->ofd < 0) return -9;
        if (vfs_lseek(b->ofd, (off_t)off, 0) != (off_t)off) return -5;
        int total = 0;
        while (total < len) {
            ssize_t r = vfs_read(b->ofd, (uint8_t*)buf + total, (size_t)(len - total));
            if (r <= 0) break;
            total += (int)r;
        }
        return total;
    }

    /* LINUX_BLOB_DISK: 扇区对齐流式读, 内部处理非对齐 off/len */
    uint8_t* out = (uint8_t*)buf;
    int done = 0;
    while (done < len) {
        uint64_t cur = off + (uint64_t)done;
        uint32_t lba = b->lba + (uint32_t)(cur / 512u);
        int in_sec = (int)(cur % 512u);
        int left = len - done;
        if (in_sec == 0 && left >= 512) {
            int nsec = left / 512;
            if (nsec > LINUX_BLOB_WIN_SECS) nsec = LINUX_BLOB_WIN_SECS;
            if (nsec > LINUX_BLOB_ATA_MAX_SECS) nsec = LINUX_BLOB_ATA_MAX_SECS;
            if (ata_read_sectors(lba, (uint8_t)nsec, g_blob_win) != 0) return -5;
            for (int i = 0; i < nsec * 512; i++) out[done + i] = g_blob_win[i];
            done += nsec * 512;
        } else {
            if (ata_read_sectors(lba, 1, g_blob_win) != 0) return -5;
            int n = 512 - in_sec;
            if (n > left) n = left;
            for (int i = 0; i < n; i++) out[done + i] = g_blob_win[in_sec + i];
            done += n;
        }
    }
    return done;
}

uint64_t linux_blob_size(const linux_blob_t* b) { return b ? b->size : 0; }

void linux_blob_close(linux_blob_t* b) {
    if (!b) return;
    if (b->kind == LINUX_BLOB_VFS && b->ofd >= 0) vfs_close(b->ofd);
    b->kind = LINUX_BLOB_NONE;
    b->ofd = -1;
}

void linux_blob_reset(void) {
    g_manifest.count = 0;
    g_manifest.loaded = 0;
}

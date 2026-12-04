// vfs.c - Linux 风格路径化 VFS (见 vfs.h)
#include "vfs.h"
#include "filesys.h"
#include "layout.h"
#include "kheap.h"
#include "procfs.h"
#include "sysfs.h"
#include "devfs.h"
#include <stdint.h>
#include <stddef.h>

// ---------------- 本地字符串助手 (内核无统一 libc) ----------------
static int  v_strlen(const char* s){ int n=0; while(s[n])n++; return n; }
static int  v_strcmp(const char* a, const char* b){
    while(*a && *a==*b){a++;b++;}
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
static int  v_strncmp(const char* a, const char* b, int n){
    for (int i=0;i<n;i++){ if (a[i]!=b[i]) return (int)(unsigned char)a[i]-(int)(unsigned char)b[i]; if(!a[i]) return 0; }
    return 0;
}
static void v_strcpy(char* d, const char* s){ while((*d++ = *s++)); }
static void v_strncpy(char* d, const char* s, int n){ int i=0; while(i<n-1 && *s){d[i++]=*s++;} d[i]=0; }

// ---------------- 节点池 ----------------
typedef struct vnode {
    char      name[VFS_NAME_MAX];
    int       type;          // VN_FILE / VN_DIR / VN_DEV
    uint16_t  mode;          // 权限 + 类型位
    uint32_t  uid, gid;
    uint64_t  size;
    uint32_t  dir_lba;       // 磁盘目录: 本目录块 LBA (仅 VN_DIR 且 on_disk)
    uint32_t  parent_lba;    // 磁盘项: 父目录块 LBA (文件/子目录均用)
    uint8_t   on_disk;       // 1=由 filesys.c 持久化
    uint8_t   enumerated;    // 子项是否已枚举
    uint8_t   dev_minor;     // VN_DEV 的次设备号
    int       dev_idx;       // VN_DEV 关联的 devfs 设备索引 (-1=无)
    struct vnode* parent;
    struct vnode** kids;
    int       nkids, kidcap;
} vnode_t;

#define VFS_POOL     256
#define VFS_OPEN_MAX 64

static vnode_t  g_pool[VFS_POOL];
static int      g_pool_n;
static vnode_t* g_root;

typedef struct { int used; vnode_t* node; uint64_t off; int flags;
                 int vkind; int vh; } vfs_of_t;   // vkind: 0=普通 1=procfs 2=sysfs
static vfs_of_t g_of[VFS_OPEN_MAX];

// ---------------- 节点管理 ----------------
static vnode_t* node_alloc(const char* name, int type) {
    if (g_pool_n >= VFS_POOL) return 0;
    vnode_t* n = &g_pool[g_pool_n++];
    for (int i=0;i<(int)sizeof(*n);i++) ((uint8_t*)n)[i]=0;
    v_strncpy(n->name, name, VFS_NAME_MAX);
    n->type = type;
    n->uid = 0; n->gid = 0;
    n->mode = (type==VN_DIR)?(0040000|0755):(type==VN_DEV)?(0020000|0666):(0100000|0644);
    n->size = 0; n->dir_lba = 0; n->parent_lba = 0; n->on_disk = 0;
    n->enumerated = 0; n->dev_minor = 0; n->dev_idx = -1; n->parent = 0; n->kids = 0; n->nkids = 0; n->kidcap = 0;
    return n;
}

static void add_kid(vnode_t* parent, vnode_t* child) {
    if (!parent || !child) return;
    child->parent = parent;
    if (parent->nkids >= parent->kidcap) {
        int nc = parent->kidcap ? parent->kidcap*2 : 8;
        vnode_t** nk = (vnode_t**)kmalloc(nc * sizeof(vnode_t*));
        if (!nk) return;
        for (int i=0;i<parent->nkids;i++) nk[i]=parent->kids[i];
        if (parent->kids) kfree(parent->kids);
        parent->kids = nk; parent->kidcap = nc;
    }
    parent->kids[parent->nkids++] = child;
}

static vnode_t* find_kid(vnode_t* dir, const char* name) {
    for (int i=0;i<dir->nkids;i++)
        if (v_strcmp(dir->kids[i]->name, name)==0) return dir->kids[i];
    return 0;
}

// 惰性枚举磁盘目录的子项
static int enumerate(vnode_t* dir) {
    if (dir->enumerated) return 0;
    if (!dir->on_disk || dir->type != VN_DIR) { dir->enumerated = 1; return 0; }
    char names[FS_MAX_FILES][FS_NAME_SZ];
    uint8_t types[FS_MAX_FILES];
    int n = fs_list_in(dir->dir_lba, names, types, FS_MAX_FILES);
    if (n < 0 || n > FS_MAX_FILES) return VFS_EIO;
    for (int i=0;i<n;i++) {
        if (find_kid(dir, names[i])) continue;
        vnode_t* c = node_alloc(names[i], types[i]==FS_TYPE_DIR ? VN_DIR : VN_FILE);
        if (!c) return VFS_ENOSPC;
        c->on_disk = 1;
        c->parent_lba = dir->dir_lba;
        if (types[i]==FS_TYPE_DIR) c->dir_lba = fs_subdir_lba(dir->dir_lba, names[i]);
        else c->size = (uint64_t)fs_size_in(dir->dir_lba, names[i]);
        add_kid(dir, c);
        if (find_kid(dir, names[i]) != c) return VFS_ENOSPC;
    }
    dir->enumerated = 1;
    return 0;
}

// ---------------- 路径规范化与解析 ----------------
static int path_abs(const char* cwd, const char* path, char* out, size_t outsz) {
    if (!path || !out) return VFS_EINVAL;
    if (!path[0]) return VFS_ENOENT;
    const char* base = cwd && cwd[0] ? cwd : "/";
    const char* parts[2] = {path[0]=='/' ? "/" : base, path};
    if (parts[0][0] != '/') return VFS_EINVAL;
    // Validate source lengths before copying anything. Never truncate a path or
    // component: that could resolve a different file from the caller's request.
    for (int part=0; part<2; part++) {
        size_t n=0;
        while (n<VFS_PATH_MAX && parts[part][n]) n++;
        if (n==VFS_PATH_MAX) return VFS_ENAMETOOLONG;
    }
    char clean[VFS_PATH_MAX];
    size_t oi = 1;
    clean[0]='/';
    for (int part=0; part<2; part++) {
        const char* p = parts[part];
        while (*p) {
            while (*p=='/') p++;
            const char* comp=p;
            size_t ci=0;
            while (*p && *p!='/') { ci++; p++; }
            if (!ci || (ci==1 && comp[0]=='.')) continue;
            if (ci>=VFS_NAME_MAX) return VFS_ENAMETOOLONG;
            if (ci==2 && comp[0]=='.' && comp[1]=='.') {
                while (oi>1 && clean[oi-1]!='/') oi--;
                if (oi>1) oi--;
                continue;
            }
            size_t sep=oi>1 ? 1 : 0;
            if (ci+sep >= VFS_PATH_MAX-oi) return VFS_ENAMETOOLONG;
            if (sep) clean[oi++]='/';
            for (size_t i=0;i<ci;i++) clean[oi++]=comp[i];
        }
    }
    clean[oi]=0;
    if (oi+1 > outsz) return VFS_ENAMETOOLONG;
    v_strcpy(out, clean);
    return 0;
}

static vnode_t* resolve(const char* cwd, const char* path) {
    if (!g_root) return 0;                    // 初始化失败 (节点池耗尽): 一律 ENOENT
    char abs[VFS_PATH_MAX];
    if (path_abs(cwd, path, abs, sizeof abs) != 0) return 0;
    vnode_t* cur = g_root;
    const char* p = abs;
    if (*p=='/') p++;
    while (*p) {
        char comp[VFS_NAME_MAX]; int ci=0;
        while (*p && *p!='/') { comp[ci++]=*p; p++; }
        comp[ci]=0;
        if (*p=='/') p++;
        if (cur->type != VN_DIR) return 0;
        enumerate(cur);
        vnode_t* nx = find_kid(cur, comp);
        if (!nx) return 0;
        cur = nx;
    }
    return cur;
}

// 解析父目录 + 末段名称 (用于创建/删除)
static int resolve_parent(const char* cwd, const char* path, vnode_t** parent, char* nameout) {
    if (!g_root) return -1;                   // 初始化失败: 无根可挂
    char abs[VFS_PATH_MAX];
    int rc = path_abs(cwd, path, abs, sizeof abs);
    if (rc != 0) return rc;
    // 去掉末尾斜杠
    int l = v_strlen(abs);
    while (l>1 && abs[l-1]=='/') { abs[--l]=0; }
    // 找最后一个 '/'
    int last = -1;
    for (int i=0;i<l;i++) if (abs[i]=='/') last=i;
    if (last < 0) { *parent = g_root; v_strncpy(nameout, abs, VFS_NAME_MAX); return 0; }
    char dirpart[VFS_PATH_MAX];
    int i=0; for (;i<=last;i++) dirpart[i]=abs[i]; dirpart[i]=0; // 含末尾 '/'
    vnode_t* pd = resolve(cwd, dirpart);
    if (!pd || pd->type!=VN_DIR) return -1;
    v_strncpy(nameout, abs+last+1, VFS_NAME_MAX);
    *parent = pd;
    return 0;
}

// ---------------- 打开表 ----------------
static int of_alloc(void) {
    for (int i=0;i<VFS_OPEN_MAX;i++) if (!g_of[i].used) { g_of[i].used=1; g_of[i].node=0; g_of[i].off=0; g_of[i].flags=0; g_of[i].vkind=0; g_of[i].vh=0; return i; }
    return -1;
}
static vfs_of_t* of_get(int ofd) {
    if (ofd<0 || ofd>=VFS_OPEN_MAX || !g_of[ofd].used) return 0;
    return &g_of[ofd];
}

// ---------------- 公开 API ----------------
void vfs_init(void) {
    g_pool_n = 0;
    for (int i=0;i<VFS_OPEN_MAX;i++) g_of[i].used=0;
    g_root = node_alloc("", VN_DIR);
    if (!g_root) return;                      // 节点池耗尽: 放弃建树 (resolve 会安全返回 ENOENT)
    g_root->on_disk = 1;
    g_root->dir_lba = LBA_FS_DIR;

    // 标准 Linux 目录树 (在磁盘上确保存在, 之后枚举自动纳入)
    const char* std[] = {"bin","etc","home","tmp","var","usr","proc","dev","sys",0};
    for (int i=0; std[i]; i++) { fs_mkdir(LBA_FS_DIR, std[i]); }
    // /home/root
    uint32_t home_lba = fs_subdir_lba(LBA_FS_DIR, "home");
    if (home_lba) fs_mkdir(home_lba, "root");

    enumerate(g_root);

    // /dev 下的字符设备: 注册到 devfs 并关联 vnode (null/zero/urandom/random/tty/ptmx)
    devfs_init();
    vnode_t* dev = find_kid(g_root, "dev");
    if (dev) {
        static const char* dpaths[] = {"/dev/null","/dev/zero","/dev/urandom",
                                       "/dev/random","/dev/tty","/dev/ptmx",0};
        for (int i=0; dpaths[i]; i++) {
            const char* nm = dpaths[i] + 5;
            vnode_t* d = find_kid(dev, nm);
            if (!d) {
                d = node_alloc(nm, VN_DEV);
                if (d) { d->on_disk = 0; d->dev_minor = (uint8_t)(i + 1); add_kid(dev, d); }
            }
            if (d) d->dev_idx = devfs_find(dpaths[i]);
        }
        if (!find_kid(dev, "pts")) {
            vnode_t* pts = node_alloc("pts", VN_DIR);
            if (pts) { pts->on_disk = 0; add_kid(dev, pts); }
        }
    }
}

int vfs_open(const char* cwd, const char* path, int flags, int mode) {
    // 虚拟 FS 前缀转发 (/proc /sys): 按访问时动态生成
    char abs[VFS_PATH_MAX];
    int path_rc = path_abs(cwd, path, abs, sizeof abs);
    if (path_rc != 0) return path_rc;
    {
        if (v_strncmp(abs, "/proc/", 6) == 0) {
            int ph = procfs_open(abs);
            if (ph < 0) return VFS_ENOENT;
            int vofd = of_alloc();
            if (vofd < 0) { procfs_close(ph); return VFS_EMFILE; }
            g_of[vofd].vkind = 1; g_of[vofd].vh = ph; g_of[vofd].flags = flags;
            return vofd;
        }
        if (v_strncmp(abs, "/sys/", 5) == 0) {
            int sh = sysfs_open(abs);
            if (sh < 0) return VFS_ENOENT;
            int vofd = of_alloc();
            if (vofd < 0) { sysfs_close(sh); return VFS_EMFILE; }
            g_of[vofd].vkind = 2; g_of[vofd].vh = sh; g_of[vofd].flags = flags;
            return vofd;
        }
    }
    vnode_t* n = resolve(cwd, path);
    if (!n) {
        if (flags & VFS_O_CREAT) {
            vnode_t* parent; char nm[VFS_NAME_MAX];
            int rc = resolve_parent(cwd, path, &parent, nm);
            if (rc != 0) return rc == -1 ? VFS_ENOENT : rc;
            if (parent->type != VN_DIR) return VFS_ENOTDIR;
            vnode_t* kid = find_kid(parent, nm);      // 只查一次 (旧实现查了两遍)
            if (kid) {
                if (flags & VFS_O_EXCL) return VFS_EEXIST;
                n = kid;
            } else {
                vnode_t* c = node_alloc(nm, VN_FILE);
                if (!c) return VFS_ENOSPC;            // 节点池耗尽, 不是"文件已存在"
                c->on_disk = parent->on_disk;
                c->parent_lba = parent->dir_lba;
                c->mode = (uint16_t)((mode & 07777) | VFS_S_IFREG);
                if (parent->on_disk) { if (fs_write_in(parent->dir_lba, nm, "") != 0) return VFS_ENOSPC; }
                add_kid(parent, c);
                n = c;
            }
        } else return VFS_ENOENT;
    }
    if ((flags & VFS_O_DIRECTORY) && n->type != VN_DIR) return VFS_ENOTDIR;

    int ofd = of_alloc();
    if (ofd < 0) return VFS_EMFILE;
    g_of[ofd].node = n;
    g_of[ofd].flags = flags;
    g_of[ofd].off = 0;
    if (n->type == VN_FILE) {
        if (flags & VFS_O_TRUNC) {
            if (n->on_disk) fs_write_in(n->parent_lba, n->name, "");
            n->size = 0;
        }
        if (flags & VFS_O_APPEND) g_of[ofd].off = n->size;
    }
    return ofd;
}

ssize_t vfs_read(int ofd, void* buf, size_t len) {
    vfs_of_t* o = of_get(ofd);
    if (!o) return VFS_EBADF;
    if (!len) return 0;
    if (!buf || len > INT32_MAX) return VFS_EINVAL;
    if (o->vkind == 1) return (ssize_t)procfs_read(o->vh, buf, (int)len);
    if (o->vkind == 2) return (ssize_t)sysfs_read(o->vh, buf, (int)len);
    vnode_t* n = o->node;
    if (n->type == VN_DEV) {
        if (n->dev_idx >= 0) return (ssize_t)devfs_read(n->dev_idx, buf, (int)len);
        return 0;                                  // /dev/null|zero sink: EOF
    }
    if (n->type != VN_FILE) return VFS_EISDIR;
    if (!n->on_disk) return 0;
    uint64_t off = o->off;
    if (off >= n->size) return 0;
    if (n->size > FS_MAX_SIZE) return VFS_EIO;
    char* tmp = (char*)kmalloc((size_t)n->size + 1);
    if (!tmp) return VFS_ENOSPC;
    int got = fs_read_any_in(n->parent_lba, n->name, tmp, (int)n->size + 1);
    if (got < 0 || (uint64_t)got > n->size) { kfree(tmp); return VFS_EIO; }
    // A stale vnode size must not expose the unread tail of the allocation.
    uint32_t remain = ((uint64_t)got > off) ? (uint32_t)((uint64_t)got - off) : 0;
    uint32_t tocopy = remain < len ? remain : (uint32_t)len;
    for (uint32_t i=0;i<tocopy;i++) ((char*)buf)[i] = tmp[off+i];
    kfree(tmp);
    o->off = off + tocopy;
    return (ssize_t)tocopy;
}

ssize_t vfs_write(int ofd, const void* buf, size_t len) {
    vfs_of_t* o = of_get(ofd);
    if (!o) return VFS_EBADF;
    if (o->vkind) return VFS_EACCES;              // 虚拟文件只读
    if (!len) return 0;
    if (!buf) return VFS_EINVAL;
    vnode_t* n = o->node;
    if (n->type == VN_DEV) {
        if (len > INT32_MAX) return VFS_EINVAL;
        if (n->dev_idx >= 0) return (ssize_t)devfs_write(n->dev_idx, buf, (int)len);
        return (ssize_t)len;                       // sink
    }
    if (n->type != VN_FILE) return VFS_EISDIR;
    if (!n->on_disk) return VFS_EIO;
    uint64_t off = (o->flags & VFS_O_APPEND) ? n->size : o->off;
    const uint32_t maxsz = FS_MAX_SIZE - 4; // exact-length disk format prefix
    if (off > maxsz || len > maxsz-off || n->size > maxsz) return VFS_EFBIG;
    uint32_t oldsz = (uint32_t)n->size;
    uint32_t newsz = (uint32_t)off + (uint32_t)len;
    if (newsz < oldsz) newsz = oldsz;
    char* nb = (char*)kmalloc(newsz + 1);
    if (!nb) return VFS_ENOSPC;
    for (uint32_t i=0;i<=newsz;i++) nb[i] = 0;
    if (oldsz > 0) {
        int got = fs_read_any_in(n->parent_lba, n->name, nb, (int)oldsz + 1);
        if (got < 0 || (uint32_t)got != oldsz) { kfree(nb); return VFS_EIO; }
    }
    for (uint32_t i=0;i<len;i++) nb[off+i] = ((const char*)buf)[i];
    // Preserve embedded NUL bytes and zero-filled seek gaps. Existing text
    // files remain readable through fs_read_any_in before conversion on write.
    if (fs_write_bin_in(n->parent_lba, n->name, nb, (int)newsz) != 0) {
        kfree(nb);
        return VFS_EIO;
    }
    n->size = newsz;
    o->off = off + len;
    kfree(nb);
    return (ssize_t)len;
}

int vfs_close(int ofd) {
    vfs_of_t* o = of_get(ofd);
    if (!o) return VFS_EBADF;
    if (o->vkind == 1) procfs_close(o->vh);
    else if (o->vkind == 2) sysfs_close(o->vh);
    o->used = 0; o->node = 0; o->vkind = 0; o->vh = 0;
    return 0;
}

off_t vfs_lseek(int ofd, off_t off, int whence) {
    vfs_of_t* o = of_get(ofd);
    if (!o) return VFS_EBADF;
    uint64_t base;
    if (whence == 0) base = 0;
    else if (whence == 1) base = o->off;
    else if (whence == 2) base = o->node ? o->node->size : 0;
    else return VFS_EINVAL;
    if (base > INT64_MAX) return VFS_EINVAL;
    if (off >= 0) {
        if ((uint64_t)off > (uint64_t)INT64_MAX-base) return VFS_EINVAL;
        o->off = base+(uint64_t)off;
    } else {
        // -(INT64_MIN) is undefined; form its magnitude without signed overflow.
        uint64_t delta = (uint64_t)(-(off+1))+1;
        if (delta > base) return VFS_EINVAL;
        o->off = base-delta;
    }
    return (off_t)o->off;
}

static void fill_stat(vnode_t* n, vfs_stat_t* st) {
    for (int i=0;i<(int)sizeof(*st);i++) ((uint8_t*)st)[i]=0;
    st->st_dev = 1;
    st->st_ino = (uint64_t)((uintptr_t)n - (uintptr_t)g_pool) / (uint64_t)sizeof(vnode_t) + 1;
    st->st_nlink = (n->type==VN_DIR) ? 2 : 1;
    st->st_mode = n->mode;
    st->st_uid = n->uid;
    st->st_gid = n->gid;
    st->st_rdev = n->type==VN_DEV ? (uint64_t)n->dev_minor : 0;
    st->st_size = n->size;
    st->st_blksize = 512;
    st->st_blocks = (n->size + 511) / 512;
    // 固定时间戳 (避免 ls -l 显示 1970): 1790000000 = 2026-09-21 14:13:20 UTC
    st->st_atim_sec = 1790000000ULL; st->st_atim_nsec = 0;
    st->st_mtim_sec = 1790000000ULL; st->st_mtim_nsec = 0;
    st->st_ctim_sec = 1790000000ULL; st->st_ctim_nsec = 0;
}

int vfs_stat(const char* cwd, const char* path, vfs_stat_t* st) {
    vnode_t* n = resolve(cwd, path);
    if (!n) return VFS_ENOENT;
    fill_stat(n, st);
    return 0;
}
int vfs_lstat(const char* cwd, const char* path, vfs_stat_t* st) {
    return vfs_stat(cwd, path, st);   // 阶段1 无符号链接
}

int vfs_fstat(int ofd, vfs_stat_t* st) {
    vfs_of_t* o = of_get(ofd);
    if (!o) return VFS_EBADF;
    if (o->vkind) {   // 虚拟文件: 合成 stat
        for (int i = 0; i < (int)sizeof(*st); i++) ((uint8_t*)st)[i] = 0;
        st->st_mode = VFS_S_IFREG | 0444;
        st->st_nlink = 1;
        st->st_blksize = 512;
        return 0;
    }
    if (!o->node) return VFS_EBADF;
    fill_stat(o->node, st);
    return 0;
}

// 把目录 n 的子项按 linux_dirent64 布局写入 buf
static int vfs_dirents(vnode_t* n, void* buf, size_t len, uint64_t* cursor) {
    int rc = enumerate(n);
    if (rc != 0) return rc;
    if (*cursor >= (uint64_t)n->nkids) return 0;
    if (!buf) return VFS_EINVAL;
    uint8_t* p = (uint8_t*)buf;
    int total = 0;
    for (int i=(int)*cursor;i<n->nkids;i++) {
        vnode_t* c = n->kids[i];
        int nl = v_strlen(c->name);
        int reclen = 8 + 8 + 2 + 1 + nl + 1;       // d_ino d_off d_reclen d_type name\0
        while (reclen & 7) reclen++;                // 8 字节对齐
        if ((size_t)reclen > len-(size_t)total) return total ? total : VFS_EINVAL;
        for (int k=0;k<reclen;k++) p[k]=0;
        uint64_t* q = (uint64_t*)p;
        q[0] = (uint64_t)((uintptr_t)c - (uintptr_t)g_pool)/(uint64_t)sizeof(vnode_t) + 1; // d_ino
        q[1] = (uint64_t)(i+1);                     // d_off
        *(uint16_t*)(p+16) = (uint16_t)reclen;      // d_reclen
        uint8_t dt = (c->type==VN_DIR)?VFS_DT_DIR:(c->type==VN_DEV)?VFS_DT_CHR:VFS_DT_REG;
        *(uint8_t*)(p+18) = dt;                     // d_type
        for (int k=0;k<nl;k++) p[19+k] = (uint8_t)c->name[k];
        p[19+nl] = 0;
        p += reclen; total += reclen;
        *cursor = (uint64_t)(i+1);
    }
    return total;
}

int vfs_getdents(const char* cwd, const char* path, void* buf, size_t len) {
    vnode_t* n = resolve(cwd, path);
    if (!n) return VFS_ENOENT;
    if (n->type != VN_DIR) return VFS_ENOTDIR;
    uint64_t cursor = 0;
    return vfs_dirents(n, buf, len, &cursor);
}

// 按打开句柄枚举目录 (Linux getdents64(dirfd) 用)。
// off 保存下一项的目录 cookie；只有成功复制完整记录后才推进。
int vfs_getdents_ofd(int ofd, void* buf, size_t len) {
    vfs_of_t* o = of_get(ofd);
    if (!o) return VFS_EBADF;
    if (o->vkind) return 0;                       // 虚拟目录: 当前无枚举子项
    if (!o->node) return VFS_EBADF;
    if (o->node->type != VN_DIR) return VFS_ENOTDIR;
    return vfs_dirents(o->node, buf, len, &o->off);
}

int vfs_mkdir(const char* cwd, const char* path, int mode) {
    vnode_t* parent; char nm[VFS_NAME_MAX];
    if (resolve_parent(cwd, path, &parent, nm) != 0) return VFS_ENOENT;
    if (parent->type != VN_DIR) return VFS_ENOTDIR;
    if (find_kid(parent, nm)) return VFS_EEXIST;
    if (parent->on_disk) {
        if (fs_mkdir(parent->dir_lba, nm) != 0) return VFS_EEXIST;
    }
    vnode_t* c = node_alloc(nm, VN_DIR);
    if (!c) return VFS_ENOSPC;                 // 节点池耗尽: 返回错误而非 deref NULL
    c->on_disk = parent->on_disk;
    c->parent_lba = parent->dir_lba;
    if (parent->on_disk) c->dir_lba = fs_subdir_lba(parent->dir_lba, nm);
    c->mode = (uint16_t)((mode & 07777) | VFS_S_IFDIR);
    add_kid(parent, c);
    return 0;
}

int vfs_chmod(const char* cwd, const char* path, int mode) {
    vnode_t* n = resolve(cwd, path);
    if (!n) return VFS_ENOENT;
    n->mode = (uint16_t)((n->mode & ~07777) | (mode & 07777));
    return 0;
}

int vfs_access(const char* cwd, const char* path, int mode) {
    vnode_t* n = resolve(cwd, path);
    if (!n) return VFS_ENOENT;
    // 诚实说明: 节点上的 uid/gid/mode 只是【记录】, 当前没有任何身份模型去比对 ——
    // 内核态与 ring3 用户态一律以 root 身份运行, 因此 mode 参数不参与判定。
    // 本函数目前只做"路径是否存在"的检查 (返回 0/-ENOENT), 且【当前没有任何调用者】
    // (linux.c 的 access(21) 直接返回 0)。相关声明见 vfs.h 的说明。
    (void)mode;
    return 0;
}

int vfs_unlink(const char* cwd, const char* path) {
    vnode_t* parent; char nm[VFS_NAME_MAX];
    if (resolve_parent(cwd, path, &parent, nm) != 0) return VFS_ENOENT;
    vnode_t* n = find_kid(parent, nm);
    if (!n) return VFS_ENOENT;
    if (n->type != VN_FILE) return VFS_EISDIR;
    if (n->on_disk) fs_remove_in(parent->dir_lba, nm);
    // 从父节点孩子表摘除
    for (int i=0;i<parent->nkids;i++) if (parent->kids[i]==n) {
        for (int j=i;j<parent->nkids-1;j++) parent->kids[j]=parent->kids[j+1];
        parent->nkids--; break;
    }
    return 0;
}

int vfs_rmdir(const char* cwd, const char* path) {
    vnode_t* parent; char nm[VFS_NAME_MAX];
    if (resolve_parent(cwd, path, &parent, nm) != 0) return VFS_ENOENT;
    vnode_t* n = find_kid(parent, nm);
    if (!n) return VFS_ENOENT;
    if (n->type != VN_DIR) return VFS_ENOTDIR;
    int rc = enumerate(n);
    if (rc != 0) return rc;
    if (n->nkids > 0) return VFS_ENOTEMPTY;
    if (n->on_disk) {
        rc = fs_rmdir(parent->dir_lba, nm);
        if (rc != 0) return rc == -1 ? VFS_ENOENT : VFS_EIO;
    }
    for (int i=0;i<parent->nkids;i++) if (parent->kids[i]==n) {
        for (int j=i;j<parent->nkids-1;j++) parent->kids[j]=parent->kids[j+1];
        parent->nkids--; break;
    }
    return 0;
}

int vfs_rename(const char* cwd, const char* oldp, const char* newp) {
    vnode_t* op; char onm[VFS_NAME_MAX];
    vnode_t* np; char nnm[VFS_NAME_MAX];
    if (resolve_parent(cwd, oldp, &op, onm) != 0) return VFS_ENOENT;
    if (resolve_parent(cwd, newp, &np, nnm) != 0) return VFS_ENOENT;
    vnode_t* n = find_kid(op, onm);
    if (!n) return VFS_ENOENT;
    // The disk backend can only rename within one directory. Cross-directory
    // moves need a copy/remove transaction; do not pretend to move the vnode.
    if (op != np) return VFS_EXDEV;
    if (op->on_disk && np->on_disk) {
        if (fs_rename_in(op->dir_lba, onm, nnm) != 0) return VFS_ENOENT;
    }
    v_strncpy(n->name, nnm, VFS_NAME_MAX);
    return 0;
}

int vfs_chdir(const char* cwd, char* newcwd, size_t cwdcap, const char* path) {
    vnode_t* n = resolve(cwd, path);
    if (!n) return VFS_ENOENT;
    if (n->type != VN_DIR) return VFS_ENOTDIR;
    char abs[VFS_PATH_MAX];
    if (vfs_abs_path(cwd, path, abs, sizeof abs) != 0) return VFS_ENOENT;
    if (v_strlen(abs)+1 > (int)cwdcap) return VFS_ENAMETOOLONG;
    v_strcpy(newcwd, abs);
    return 0;
}

int vfs_abs_path(const char* cwd, const char* path, char* out, size_t outsz) {
    char abs[VFS_PATH_MAX];
    if (path_abs(cwd, path, abs, sizeof abs) != 0) return -1;
    vnode_t* n = resolve(cwd, path);
    if (!n) return -1;
    // 从根回溯拼出绝对路径 (resolve 已规范化, 这里直接用规范化串即可)
    if (v_strlen(abs)+1 > (int)outsz) return -1;
    v_strcpy(out, abs);
    return 0;
}

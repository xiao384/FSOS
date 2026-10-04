// user.c - 用户账户管理
// 磁盘布局见 layout.h (唯一权威定义)
//   超级块 { magic[4]="USR1", count, reserved }
//   UserRec[16] (512 字节)
//
// 重要: 必须存放在【内核镜像之后】的空闲扇区。旧值 LBA 64/65 落在内核镜像内部,
// 于是 user_save() 会把用户库写进内核代码区, 导致"首次启动成功后镜像被写坏,
// 之后每次启动都崩溃"的假性间歇故障。位置现由 layout.h 统一给出。
#include "user.h"
#include "ata.h"
#include "layout.h"

#define USER_SB_LBA  LBA_USER_SB
#define USER_REC_LBA LBA_USER_REC
#define SB_MAGIC0 'U'
#define SB_MAGIC1 'S'
#define SB_MAGIC2 'R'
#define SB_MAGIC3 '1'

typedef struct {
    char magic[4];
    uint8_t count;
    uint8_t reserved[507];
} SuperBlock;

static UserRec g_users[USER_MAX];
static int g_count = 0;

// 定长比较: 不因"首个不匹配字节"提前返回, 因此耗时不再随匹配前缀长度变化
// (消除前缀/长度侧信道)。长度本身仍可从循环次数推断 —— 内核没有高精度对抗需求,
// 这里只做"平凡且安全"的改进: 不早退、也绝不越过任一字符串的 NUL 继续读。
static int str_eq(const char* a, const char* b) {
    unsigned char diff = 0;
    for (;;) {
        unsigned char ca = (unsigned char)*a;
        unsigned char cb = (unsigned char)*b;
        diff |= (unsigned char)(ca ^ cb);
        if (!ca || !cb) break;
        a++; b++;
    }
    return diff == 0;
}

static void str_copy(char* dst, const char* src, int max) {
    int i = 0;
    while (src[i] && i < max - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void wipe_users(void) {
    for (int i = 0; i < USER_MAX; i++) {
        g_users[i].magic = 0;
        g_users[i].role = ROLE_NORMAL;
        g_users[i].name[0] = '\0';
        g_users[i].pass[0] = '\0';
    }
}

static void init_default_users(void) {
    wipe_users();
    g_count = 0;
    user_add("admin", "admin", ROLE_ADMIN);
    user_add("guest", "guest", ROLE_NORMAL);
}

void user_init(void) {
    SuperBlock sb;
    wipe_users();
    if (ata_read_sectors(USER_SB_LBA, 1, &sb) == 0 &&
        sb.magic[0] == SB_MAGIC0 && sb.magic[1] == SB_MAGIC1 &&
        sb.magic[2] == SB_MAGIC2 && sb.magic[3] == SB_MAGIC3 &&
        sb.count <= USER_MAX) {
        if (ata_read_sectors(USER_REC_LBA, 1, g_users) != 0) {
            init_default_users();
            return;
        }
        // 超级块里的 count 只是写入时的快照, 可能与实际记录不符 (例如上次写盘
        // 中断/部分写), 因此它只作格式校验, 真正的记录数按 magic==0x55 【重新统计】
        // (更安全: 只认带有效魔数的记录)。sb.count 因此不参与运行时判定。
        g_count = 0;
        for (int i = 0; i < USER_MAX; i++) {
            if (g_users[i].magic == 0x55) g_count++;
        }
    } else {
        init_default_users();
        user_save();
    }
}

int user_save(void) {
    SuperBlock sb;
    sb.magic[0] = SB_MAGIC0; sb.magic[1] = SB_MAGIC1;
    sb.magic[2] = SB_MAGIC2; sb.magic[3] = SB_MAGIC3;
    sb.count = (uint8_t)g_count;
    for (int i = 0; i < 507; i++) sb.reserved[i] = 0;
    if (ata_write_sectors(USER_REC_LBA, 1, g_users) != 0) return -1;
    UserRec tmp[USER_MAX];
    if (ata_read_sectors(USER_REC_LBA, 1, tmp) != 0) return -1;
    uint8_t* a = (uint8_t*)tmp;
    uint8_t* b = (uint8_t*)g_users;
    for (int i = 0; i < (int)(USER_MAX * sizeof(UserRec)); i++)
        if (a[i] != b[i]) return -1;
    if (ata_write_sectors(USER_SB_LBA, 1, &sb) != 0) return -1;
    return 0;
}

int user_count(void) { return g_count; }

const UserRec* user_get(int idx) {
    if (idx < 0 || idx >= g_count) return 0;
    return &g_users[idx];
}

int user_find(const char* name) {
    for (int i = 0; i < g_count; i++) {
        if (g_users[i].magic == 0x55 && str_eq(g_users[i].name, name))
            return i;
    }
    return -1;
}

int user_add(const char* name, const char* pass, uint8_t role) {
    if (g_count >= USER_MAX) return -1;
    if (!name[0]) return -1;
    if (user_find(name) >= 0) return -2;   // 重名
    UserRec* u = &g_users[g_count];
    u->magic = 0x55;
    u->role = role;
    str_copy(u->name, name, USER_NAME_SZ);
    str_copy(u->pass, pass, USER_PASS_SZ);
    g_count++;
    return 0;
}

int user_remove(int idx) {
    if (idx < 0 || idx >= g_count) return -1;
    // 不允许删除最后一个管理员
    if (g_users[idx].role == ROLE_ADMIN) {
        int admins = 0;
        for (int i = 0; i < g_count; i++)
            if (g_users[i].magic == 0x55 && g_users[i].role == ROLE_ADMIN) admins++;
        if (admins <= 1) return -2;
    }
    for (int i = idx; i < g_count - 1; i++) g_users[i] = g_users[i + 1];
    g_count--;
    g_users[g_count].magic = 0;
    return 0;
}

int user_rename(int idx, const char* name) {
    if (idx < 0 || idx >= g_count) return -1;
    if (!name[0]) return -1;
    for (int i = 0; i < g_count; i++) {
        if (i != idx && g_users[i].magic == 0x55 && str_eq(g_users[i].name, name))
            return -2;
    }
    str_copy(g_users[idx].name, name, USER_NAME_SZ);
    return 0;
}

int user_setpass(int idx, const char* pass) {
    if (idx < 0 || idx >= g_count) return -1;
    str_copy(g_users[idx].pass, pass, USER_PASS_SZ);
    return 0;
}

int user_setrole(int idx, uint8_t role) {
    if (idx < 0 || idx >= g_count) return -1;
    g_users[idx].role = role;
    return 0;
}

int user_verify(int idx, const char* pass) {
    if (idx < 0 || idx >= g_count) return -1;
    return str_eq(g_users[idx].pass, pass) ? 0 : -1;   // str_eq 为定长比较 (见文件头)
}

// 第一个管理员用户的索引; 没有管理员返回 -1
// (user.h 一直声明了本函数但此前全树没有定义 —— 任何调用都会链接失败)
int user_find_admin(void) {
    for (int i = 0; i < g_count; i++) {
        if (g_users[i].magic == 0x55 && g_users[i].role == ROLE_ADMIN) return i;
    }
    return -1;
}

// 提权校验: 任一管理员密码匹配即通过 (返回 0), 否则 -1。
// 说明: 密码仍是明文存储 (项目决定不做哈希, 见 crypto.h/REPAIR_NOTES.md),
// 本函数只负责"是否是某个管理员的密码", 不做任何哈希/加盐。
int user_verify_root(const char* pass) {
    if (!pass) return -1;
    for (int i = 0; i < g_count; i++) {
        if (g_users[i].magic == 0x55 && g_users[i].role == ROLE_ADMIN &&
            str_eq(g_users[i].pass, pass)) return 0;
    }
    return -1;
}

// perm.c - 权限 / 有效身份层实现
//
// 全部状态就是下面一个角色字节: 没有 uid/gid, 没有 capability, 也没有系统调用门禁。
// 被真正使用的只有 perm_can_modify() (seccenter.c / terminal.c 的判定入口);
// perm_role()/perm_is_root() 当前没有调用者, 详见 perm.h 的逐条说明。
#include "perm.h"

// 默认 ROOT: 终端历史即为最高权限, 故未显式设置时视为 root.
static uint8_t g_role = ROLE_ROOT;

void perm_set_role(uint8_t role) { g_role = role; }
uint8_t perm_role(void)          { return g_role; }               // 当前无调用者
int  perm_is_root(void)          { return g_role == ROLE_ROOT; }  // 当前无调用者
// 唯一的实际判定: 调用点见 user/seccenter.c 与 user/terminal.c
int  perm_can_modify(void) {
    return g_role == ROLE_ROOT || g_role == ROLE_ADMIN;
}

// permission.h - Permission API (gui_full_upgrade Phase 15)
//
// 权限按"当前有效身份"判定 (kernel/core/perm.c 的角色字节, 登录时由 app 写入):
//   PERM_ADMIN / PERM_INSTALL / PERM_UNINSTALL  需要 ROLE_ADMIN 或 ROLE_ROOT
//   PERM_FILE_ACCESS / PERM_NETWORK             已认证身份即可
// 身份未知 (越界值) 一律拒绝: fail closed。
// 枚举数值稳定, 不可改动 (已安装代码依赖数值)。
#ifndef PERMISSION_H
#define PERMISSION_H

typedef enum {
    PERM_FILE_ACCESS = 0,
    PERM_NETWORK,
    PERM_INSTALL,
    PERM_UNINSTALL,
    PERM_ADMIN,
} permission_type_t;

// 请求权限 (返回 1=授予, 0=拒绝)
// 裸机无授权对话框通道: 不凭空授予, 等同 permission_check。
int permission_request(permission_type_t type);

// 检查权限 (返回 1=已有, 0=无)
int permission_check(permission_type_t type);

#endif // PERMISSION_H

// permission.c - Permission API 实现 (gui_full_upgrade Phase 15)
//
// FSOS 裸机: 权限按"当前有效身份"判定, 身份即 kernel/core/perm.c 维护的角色字节
// (登录时由 app 写入, 终端按既有策略以 ROOT 运行)。
//
// 旧实现对所有请求无条件返回 1, 使沙盒绕过批准/信任列表/策略保存的"仅管理员"
// 门形同虚设。此处改为按身份真实裁决, 未知身份一律拒绝 (fail closed)。
//
// 说明: perm.c 未显式设置身份时默认 ROLE_ROOT ("终端历史即最高权限", 见 perm.h),
// 这是内核既有策略; 本层只忠实反映当前身份, 不擅自增加"是否已登录 GUI"的门槛
// (否则终端 root 流程会被误拒)。
#include "permission.h"
#include "perm.h"      // perm_role() + ROLE_* (kernel/core)
#include "user.h"      // ROLE_NORMAL / ROLE_ADMIN / ROLE_ROOT

// 身份是否已建立 (排除越界/未初始化的垃圾值)
static int perm_role_known(void) {
    uint8_t r = perm_role();
    return r == ROLE_NORMAL || r == ROLE_ADMIN || r == ROLE_ROOT;
}

// 是否具备管理权限: ADMIN 及以上 (ROOT 为最高身份, 天然包含管理员权限)
static int perm_is_admin_role(void) {
    return perm_role() == ROLE_ADMIN || perm_role() == ROLE_ROOT;
}

// 检查权限 (返回 1=已有, 0=无)
int permission_check(permission_type_t type) {
    if (!perm_role_known()) return 0;          // 身份未知 => 拒绝

    switch (type) {
        case PERM_ADMIN:
        case PERM_INSTALL:                      // 安装软件 = 管理动作
        case PERM_UNINSTALL:                    // 卸载软件 = 管理动作
            return perm_is_admin_role();
        case PERM_FILE_ACCESS:
        case PERM_NETWORK:
            return 1;                           // 已认证身份均可读写文件/使用网络
        default:
            return 0;                           // 未知权限类型 => 拒绝
    }
}

// 请求权限 (返回 1=授予, 0=拒绝)
// 裸机没有"授权对话框"通道, 不能凭空授予: 直接按当前身份裁决。
int permission_request(permission_type_t type) {
    return permission_check(type);
}

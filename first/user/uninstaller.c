// uninstaller.c - 卸载器实现 (gui_full_upgrade Phase 17)
//
// 诚实性说明: FSOS 当前没有"已安装软件"的注册表/清单 (installer.c 是系统安装向导,
// 不维护应用清单), 也没有包解包格式, 因此无法枚举要删除的文件, 更无法安全地执行
// 卸载。旧实现两个函数都 return 0 (=成功) 却什么也没做 —— 调用方会以为软件已经
// 卸载干净。此处改为明确返回失败: 卸载未实现。
#include "uninstaller.h"

// 卸载 (complete=1 清理所有 / complete=0 保留用户配置)
// 返回: 0=成功, -1=失败 (当前: 未实现)
int uninstaller_run(int complete) {
    (void)complete;
    // 未实现: 无已安装软件清单, 无法确定"该删哪些文件";
    // 在无法确认目标集合时执行删除反而危险, 因此不做任何删除并明确失败。
    return -1;
}

// 完全卸载: 返回 0=成功, -1=失败 (当前: 未实现)
int uninstaller_complete(void) {
    // 未实现: 见 uninstaller_run
    return -1;
}

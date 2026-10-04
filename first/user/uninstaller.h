// uninstaller.h - 卸载器接口 (gui_full_upgrade Phase 17)
//
// 状态: **未实现**。无已安装软件清单, 无法确定删除目标, 因此两个入口都返回 -1;
// 调用方不得把返回值当成"已卸载"以外的含义。
#ifndef UNINSTALLER_H
#define UNINSTALLER_H

// 卸载 (complete=1 清理所有 / complete=0 保留用户配置)
// 返回: 0=成功, -1=失败 (当前恒为 -1: 未实现)
int uninstaller_run(int complete);

// 完全卸载
// 返回: 0=成功, -1=失败 (当前恒为 -1: 未实现)
int uninstaller_complete(void);

#endif // UNINSTALLER_H

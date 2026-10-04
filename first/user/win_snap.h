// win_snap.h - Window Snap 接口 (gui_full_upgrade Phase 4)
//
// 拖动窗口至屏幕边缘触发半屏/最大化/四分之一屏贴靠。
// 设计依据: .codeartsdoer/specs/gui_full_upgrade/design.md 3.4
#ifndef WIN_SNAP_H
#define WIN_SNAP_H

#include "window.h"

// 拖动时检测 Snap 触发区域。返回 snap_region_t (SNAP_NONE = 未触发)
snap_region_t win_snap_on_drag(app_t* a, int mx, int my);

// 绘制 Snap 预览 (半透明 accent 色填充目标区域)
void win_snap_preview_draw(snap_region_t region);

// 提交 Snap: 保存原几何, 按 region 设置新几何
void win_snap_commit(app_t* a, snap_region_t region);

// 还原 Snap: 恢复原几何, snap_region = SNAP_NONE
void win_snap_restore(app_t* a);

#endif // WIN_SNAP_H
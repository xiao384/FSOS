# GUI macOS 风格改造 - 编码任务规划

> 本文档将 `gui_macos_style` 的技术设计方案转化为可执行、可验收的任务清单。
> 改造范围：`first/user/` 目录下 theme.c / theme_api.h / shell.c / taskbar.c / window.c / wm.c。
> 不改动文件：gfx.c / gfx.h / vga.c / vga.h / app.c 及各应用 / composator.c / animation.c / icon.c / cjk.c。
> 命名约束：所有新增 C 函数使用 snake_case（如 dock_magnify、topbar_draw、win_controls_draw）。
> 令牌约束：所有颜色/圆角/间距必须经 Theme API（theme_get_metric / theme_get_radius / theme_get_color_idx）获取，禁止硬编码魔法数。

---

## 1. Theme 度量令牌扩展（基础设施）

> 为后续 Dock / 顶栏 / 窗口控件改造提供统一度量查询入口。
> 本组任务无外部依赖，是其余改造组的前置依赖（被依赖者在前）。

### 1.1 扩展 metric_token_t 枚举（追加 11 项令牌）
- [ ] 在 `first/user/theme_api.h` 第 109-110 行 `metric_token_t` 枚举末尾追加 11 项：`METRIC_DOCK_HEIGHT`、`METRIC_DOCK_MARGIN_BOTTOM`、`METRIC_DOCK_ICON_SPACING`、`METRIC_DOCK_ICON_SIZE`、`METRIC_DOCK_MAGNIFY_FACTOR`、`METRIC_TOPBAR_HEIGHT`、`METRIC_TOPBAR_PADDING_X`、`METRIC_TOPBAR_ITEM_SPACING`、`METRIC_WIN_CONTROL_RADIUS`、`METRIC_WIN_CONTROL_SPACING`、`METRIC_WIN_CONTROL_MARGIN_LEFT`，保持既有 6 项枚举值不变（向后兼容）

### 1.2 扩展 theme_get_metric 实现新增令牌返回值
- [ ] 在 `first/user/theme.c` 第 231 行 `theme_get_metric` 的 switch 中新增 11 个 case 分支，按 `gfx_height()>=900` 分高低分辨率档返回：`METRIC_DOCK_HEIGHT`(56/64)、`METRIC_DOCK_MARGIN_BOTTOM`(6/8)、`METRIC_DOCK_ICON_SPACING`(12/14)、`METRIC_DOCK_ICON_SIZE`(40/48)、`METRIC_DOCK_MAGNIFY_FACTOR`(150/150，定点数=1.5×100)、`METRIC_TOPBAR_HEIGHT`(24/28)、`METRIC_TOPBAR_PADDING_X`(12/14)、`METRIC_TOPBAR_ITEM_SPACING`(20/24)、`METRIC_WIN_CONTROL_RADIUS`(6/7)、`METRIC_WIN_CONTROL_SPACING`(8/10)、`METRIC_WIN_CONTROL_MARGIN_LEFT`(12/14)，default 分支保持不变

---

## 2. Dock 改造（taskbar.c → macOS 风格 Dock）

> 将全宽底部任务栏改造为居中悬浮半透明圆角 Dock，含放大效果与底部阴影。
> 依赖：任务组 1（使用 METRIC_DOCK_* 令牌）。
> 关键决策：Dock 悬浮叠加于最大化窗口之上（决策 1）；保留开始/搜索为普通图标（决策 2）；时钟迁移至顶栏（决策 3）。

### 2.1 移除开始按钮独占布局与系统托盘/时钟绘制
- [ ] 在 `first/user/taskbar.c` 的 `items()` 函数中移除 `ACT_START`/`ACT_SEARCH` 的独占左侧特殊布局，将其作为普通图标纳入图标列表统一排列（保留功能，仅去除独占样式）
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_draw` 中删除 `tray` 区绘制段与时钟绘制段（时钟迁移至顶部菜单栏，见任务组 3），移除 `rtc_update()` 调用

### 2.2 改造 geometry() 为居中悬浮布局
- [ ] 在 `first/user/taskbar.c` 的 `geometry()` 函数中移除 `tray` 右侧占位计算，改为按图标总数与 `METRIC_DOCK_ICON_SPACING`/`METRIC_DOCK_ICON_SIZE` 计算 Dock 总宽度，居中 `x=(VGA_W-total_w)/2`，返回 Dock 实际宽度而非全宽
- [ ] 在 `geometry()` 中实现图标超屏宽自适应：当总宽度超过 `VGA_W*90%` 时按比例缩小图标尺寸与间距，图标尺寸下限 16px

### 2.3 改造 taskbar_draw 背景为半透明圆角 + 底部阴影
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_draw` 中将全宽背景填充改为 Dock 矩形区域填充：LFB 32bpp 模式调用 `gfx_fill_round_rgb_alpha`（圆角半径取 `theme_get_radius(RADIUS_PANEL_T)`，alpha=220）实现半透明亚克力；8bpp 模式降级为 `COLOR_BG_TASKBAR` 实色圆角
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_draw` 中新增 Dock 底部柔和阴影绘制：在 Dock 矩形下方 `SHADOW_OFF` 偏移处绘制半透明深色带（复用 `COLOR_SHADOW` 令牌与 alpha 叠加）

### 2.4 实现 Dock 图标放大效果
- [ ] 在 `first/user/taskbar.c` 中新增 static 函数 `dock_magnify(int hovered_idx, int base_size)` 计算悬停图标放大尺寸：复用既有 `hover_anim`（`ANIM_HOVER` 120ms）动画进度驱动尺寸从 `base_size` 插值至 `base_size * magnify_factor / 100`，`magnify_factor` 取 `theme_get_metric(METRIC_DOCK_MAGNIFY_FACTOR)`
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_draw` 图标绘制段调用 `dock_magnify` 获取当前帧尺寸，传入 `draw_icon_big(kind, size)` 绘制放大图标；鼠标移出时 `anim_cancel` 后重启动画回缩至 `base_size`，避免尺寸跳变

### 2.5 改造 taskbar_get_rect 返回 Dock 实际矩形
- [ ] 在 `first/user/taskbar.c` 第 28 行 `taskbar_get_rect` 中将全宽返回改为 Dock 居中悬浮矩形：`*x`/`*w` 由 `geometry()` 计算，`*y=VGA_H - dock_height - dock_margin_bottom`，`*h=dock_height`（dock_height/dock_margin_bottom 取 `theme_get_metric`）

### 2.6 改造 taskbar_hit_action 为 Dock 矩形命中
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_hit_action` 中将全宽命中判断改为 Dock 实际矩形内命中，矩形外直接返回 -1；矩形内按图标坐标命中返回 `ACT_*` 或应用索引

---

## 3. 顶部全局菜单栏恢复（shell.c）

> 恢复当前被禁用的顶部菜单栏，实现半透明亚克力背景 + 左侧菜单名 + 右侧时钟/状态。
> 依赖：任务组 1（使用 METRIC_TOPBAR_* 令牌）。
> 关键决策：时钟仅显示在顶栏（决策 3）；半透明纯色不启用模糊（决策 5）。

### 3.1 实现 desktop_topbar_h 返回顶栏高度令牌
- [ ] 在 `first/user/shell.c` 第 57 行 `desktop_topbar_h` 中将 `return 0` 改为 `return theme_get_metric(METRIC_TOPBAR_HEIGHT)`，激活 `wm.c` 中 `wm_draw_all`/`wm_inval_motion` 的顶栏绘制路径

### 3.2 实现 desktop_draw_topbar 顶栏完整绘制
- [ ] 在 `first/user/shell.c` 第 59 行 `desktop_draw_topbar` 中实现半透明亚克力背景：LFB 32bpp 模式调用 `gfx_fill_round_rgb_alpha(0,0,VGA_W-1,topbar_h-1, r=0, alpha=220)`（顶边贴屏无圆角）；8bpp 模式降级为 `COLOR_BG_TASKBAR` 实色填充
- [ ] 在 `desktop_draw_topbar` 中实现左侧内容：`VGA_W>=480` 时绘制 "FSOS" 标志 + 活动应用菜单名（占位"文件""编辑""视图"），低分辨率时仅绘制 "FSOS" 标志避免与右侧时钟重叠
- [ ] 在 `desktop_draw_topbar` 中实现右侧内容：调用 `rtc_update()` 读取时钟，`rtc_ok` 为真时格式化 `rtc_h:rtc_m` 显示 HH:MM，为假时显示 "--:--" 占位；从右向左排列时钟与状态指示占位（网络/音量）

---

## 4. 桌面图标布局调整（左侧 → 右侧起排网格）

> 将桌面图标从左上角 (8,8) 垂直堆叠改为右侧起排网格。
> 依赖：任务组 1（使用度量令牌）、任务组 3（避开顶栏高度）。
> 关键决策：单列靠右超出向左扩展（决策 6）。

### 4.1 改造 desktop_icon_rect 为右侧起排网格算法
- [ ] 在 `first/user/shell.c` 第 62 行 `desktop_icon_rect` 中将起始坐标公式改为右侧起排：`start_x = VGA_W - cellw - right_margin`（right_margin≥8），`start_y = desktop_topbar_h() + top_margin`（top_margin≥8，避开顶栏），列方向从右向左扩展 `x = start_x - col * cellw`，行内自上而下 `y = start_y + (i % rows) * cellh`，`rows` 按 `(WM_TASKBAR_Y - topbar_h - top_margin) / cellh` 计算

### 4.2 改造 desktop_draw_icons 圆角半径令牌化
- [ ] 在 `first/user/shell.c` 的 `desktop_draw_icons` 选中高亮绘制段将硬编码圆角半径 6 改为 `theme_get_radius(RADIUS_CTRL)`，消除魔法数

---

## 5. 窗口控件改造（右上角叉框横 → 左上角红黄绿圆形）

> 将窗口控件从标题栏右侧非圆形符号改为左上角红黄绿圆形按钮。
> 依赖：任务组 1（使用 METRIC_WIN_CONTROL_* 令牌）。
> 关键决策：重映射 btn 序号为 macOS 顺序 0=close红/1=min黄/2=max绿（决策 4）。

### 5.1 改造 wm_win_btn_x 为左侧公式
- [ ] 在 `first/user/window.c` 第 28 行 `wm_win_btn_x` 中将右侧公式 `a->x+a->w-1-(btn+1)*btn_size()` 改为左侧公式 `a->x + win_control_margin_left + btn * (2 * win_control_radius + win_control_spacing)`（三项度量取 `theme_get_metric`）

### 5.2 改造 wm_draw_window 控件为红黄绿圆形 + 悬停符号
- [ ] 在 `first/user/window.c` 的 `wm_draw_window` 控件绘制段（第 67-73 行）将叉号/方框/横线绘制改为圆形填充：LFB 32bpp 模式调用 `gfx_fill_round_rgb_aa` 绘制三圆形，颜色分别取 `COLOR_DANGER`(红)/`COLOR_WARNING`(黄)/`COLOR_SUCCESS`(绿)；8bpp 模式降级为 `COL_LRED`/`COL_YELLOW`/`COL_LGREEN` 索引填充圆
- [ ] 在控件绘制段新增悬停符号叠加：鼠标在控件圆形内时叠加符号（红:× 黄:− 绿:+），移出时保持纯色圆点；符号颜色取高对比前景色

### 5.3 同步 wm_hit_test 控件命中映射
- [ ] 在 `first/user/window.c` 第 104 行 `wm_hit_test` 控件命中循环中将映射改为 `i==0?HT_CLOSE:i==1?HT_MIN:HT_MAX`（对齐 macOS 顺序 0=close/1=min/2=max），`HT_CLOSE`/`HT_MIN`/`HT_MAX` 命中语义不变

### 5.4 改造窗口标题文字位置至控件右侧
- [ ] 在 `first/user/window.c` 的 `wm_draw_window` 标题文字绘制段（第 75 行）将 `x+30` 起始坐标改为控件区右边界 + 间距：`a->x + win_control_margin_left + 3*(2*win_control_radius + win_control_spacing) + title_gap`，确保标题文字在控件右侧且不重叠

---

## 6. 窗口标题栏亚克力效果

> 将窗口标题栏从实色改为深色半透明亚克力背景。
> 依赖：任务组 1（令牌）、任务组 5（控件位置）。
> 关键决策：半透明纯色叠加不启用模糊（决策 5）。

### 6.1 改造 wm_draw_window 标题栏为半透明亚克力
- [ ] 在 `first/user/window.c` 的 `wm_draw_window` 标题栏填充段将实色 `fill_round(x,y,...,title)` 改为：LFB 32bpp 模式调用 `gfx_fill_round_rgb_alpha` 半透明叠加（alpha=220，圆角半径未最大化时取 `RADIUS_WINDOW_T`、最大化时取 0 直角）；8bpp 模式保留 `COLOR_BG_TITLE` 实色降级
- [ ] 在标题栏绘制段确保聚焦态边框使用 `COLOR_BORDER_FOCUS`（亮蓝）、非聚焦态使用 `COLOR_BORDER`（暗灰），标题文字聚焦态高对比、非聚焦态降为 `COLOR_FG_SOFT`

---

## 7. 窗口最大化与约束联动（避开顶部菜单栏）

> 调整窗口最大化几何与约束上界，使窗口顶边避开顶部菜单栏。
> 依赖：任务组 3（顶栏高度）。

### 7.1 改造 wm_toggle_maximize 最大化几何避开顶栏
- [ ] 在 `first/user/window.c` 第 52 行 `wm_toggle_maximize` 中将最大化几何 `a->y=0` 改为 `a->y=desktop_topbar_h()`，`a->h=WM_TASKBAR_Y` 改为 `a->h=WM_TASKBAR_Y - desktop_topbar_h()`，确保最大化窗口顶边起始=顶部菜单栏高度、不被顶栏遮挡

### 7.2 改造 wm_constrain 窗口上界避开顶栏
- [ ] 在 `first/user/window.c` 第 34 行 `wm_constrain` 中将窗口 y 上界约束从 0 改为 `desktop_topbar_h()`，拖拽窗口时不得拖入顶栏区域

---

## 8. wm.c 布局联动调整

> 同步 wm.c 主循环中顶栏与 Dock 的布局联动。
> 依赖：任务组 2（Dock 矩形）、任务组 3（顶栏高度）。

### 8.1 改造 wm_layout_init 窗口初始 y 避开顶栏
- [ ] 在 `first/user/wm.c` 第 645 行 `wm_layout_init` 中将窗口初始 y 坐标从 0 调整为 `desktop_topbar_h() + margin`，确保新打开窗口不被顶栏遮挡

### 8.2 同步 wm_inval_motion 顶栏与 Dock 热区
- [ ] 在 `first/user/wm.c` 第 728 行 `wm_inval_motion` 中确认顶栏热区失效已使用 `desktop_topbar_h()`（存量 `th` 变量已存在），将 Dock 热区失效从全宽任务栏改为 `taskbar_get_rect` 返回的 Dock 实际矩形，避免无效重绘

### 8.3 验证 wm_draw_all 顶栏与 Dock 绘制顺序
- [ ] 在 `first/user/wm.c` 第 685 行 `wm_draw_all` 中确认顶栏绘制（`if(top_h) desktop_draw_topbar()`）在壁纸之后、窗口之前；Dock 绘制（`taskbar_draw`）在窗口循环之后，实现 Dock 悬浮叠加于最大化窗口之上（决策 1）

---

## 9. 构建验证

> 确保改造后项目通过现有 CMake 构建链无新增错误/警告。
> 依赖：任务组 1-8 全部完成。

### 9.1 执行 CMake 完整构建
- [ ] 在项目根目录执行完整 CMake 构建，确认构建成功且无新增编译错误/警告；若失败则定位错误文件与行号并修复（优先检查枚举追加、函数签名、未声明变量）

### 9.2 修复构建问题并回归
- [ ] 针对构建产生的错误逐项修复，每修复一项后重新构建直至全量通过；记录修改文件清单与变更原因

---

## 10. 功能验证与测试

> 确保 macOS 风格布局正确呈现且现有功能不回归。
> 依赖：任务组 9（构建通过）。

### 10.1 双显示模式验证（32bpp LFB / 8bpp 调色板）
- [ ] 在 QEMU/VMware 中分别以 32bpp LFB 真彩模式与 8bpp 调色板模式启动 FSOS，验证 Dock/顶栏/窗口标题栏在 32bpp 下呈半透明亚克力、8bpp 下降级为深色实色，布局无错位/乱码

### 10.2 分辨率自适应验证
- [ ] 在 320x200（mode13h 兼容）、1024x768、1920x1080 三档分辨率下启动，验证 Dock 居中悬浮左右可见壁纸、顶栏贴顶全宽、桌面图标右侧起排、窗口控件左上角红黄绿，无溢出/重叠/遮挡关键内容

### 10.3 应用功能不回归验证（10 个应用逐个测试）
- [ ] 逐个打开 10 个应用（关于/用户/时钟/设置/开发/编辑器/文件管理器/磁盘工具/任务管理器/终端），执行打开→操作（拖拽/键盘/点击控件）→关闭流程，验证行为与改造前一致：红色控件关闭、黄色控件最小化至 Dock、绿色控件最大化/还原、Dock 图标下运行指示圆点正确显示/消失

### 10.4 Dock 交互验证
- [ ] 验证鼠标移入 Dock 图标时图标放大（≥1.3 倍）、移出恢复原尺寸；单击未打开应用启动并显示运行指示圆点、单击已打开未聚焦应用聚焦窗口、单击已聚焦应用最小化窗口；Dock 无开始按钮独占左侧、无系统托盘、无时钟

### 10.5 顶栏与时钟验证
- [ ] 验证顶栏左侧显示 "FSOS" + 活动应用菜单名、右侧显示 HH:MM 时钟与状态指示；RTC 不可用时显示 "--:--" 占位；低分辨率（<480px）时左侧仅显示 "FSOS" 不与右侧重叠

### 10.6 性能验证（帧率不回归）
- [ ] 在 VMware 中 1024x768 32bpp 模式运行桌面交互，对比改造前后帧率（目标 ≥30 FPS），验证 Dock 单帧绘制耗时 ≤ 全屏 15%、顶栏单帧绘制耗时 ≤ 全屏 5%

---

## 11. 代码审查与变更确认

> 确保交付质量与改造范围可控。
> 依赖：任务组 10（功能验证通过）。

### 11.1 snake_case 命名审查
- [ ] 审查新增 C 函数命名（`dock_magnify` 等）符合 snake_case 规范，无驼峰/下划线混用

### 11.2 主题令牌复用审查
- [ ] 审查新增绘制代码中颜色/半径/间距均经 `theme_get_metric`/`theme_get_radius`/`theme_get_color_idx` 获取，无硬编码魔法数（圆角半径 6、间距 8、alpha 220 等均改为令牌或常量）

### 11.3 改造范围与不改动文件确认
- [ ] 确认改动仅限 `first/user/` 下 theme_api.h / theme.c / shell.c / taskbar.c / window.c / wm.c 六个文件；gfx.c / gfx.h / vga.c / vga.h / app.c 及各应用 / composator.c / animation.c / icon.c / cjk.c 未被修改

### 11.4 设计与实现一致性核对
- [ ] 核对 design.md 7 项关键决策（Dock 悬浮叠加、保留开始/搜索为普通图标、时钟仅顶栏、btn 序号重映射、半透明不模糊、图标右侧单列扩展、扩展枚举复用统一查询）在代码中均已落实
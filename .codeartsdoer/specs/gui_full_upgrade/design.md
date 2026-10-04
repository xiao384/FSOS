# FSOS GUI Framework 全面升级 — 实现方案设计文档

> **设计方向**：70% macOS + 20% Windows 11 + 10% FSOS Identity
> **覆盖范围**：17 个 Phase（架构分析 → Theme → Font → WM → Compositor → Shell → Dock → Launcher → Animation → Control → FileMgr → Editor → Terminal → DevStudio/TaskMgr/Settings → PAL → Host Compat → Installer/Updater）
> **核心约束**：不破坏现有功能 / 稳定性优先 / Theme API 复用 / snake_case 命名 / 每 Phase 可编译可回滚 / 裸机性能优先
> **基础**：在 gui_framework / gui_macos_style / gui_visual_align / cross_platform 已交付成果之上增量扩展

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能（完全匹配或高度相似，可直接复用）

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| Theme API 运行时令牌查询（color/font/radius/padding/metric/anim/blur） | `theme_get_color` / `theme_get_color_idx` / `theme_get_radius` / `theme_get_padding` / `theme_get_metric` / `theme_get_anim_duration` / `theme_get_blur_radius` 已完备 | theme_api.h:116-161, theme.c | 100% |
| 21 项颜色令牌（含 SUCCESS/WARNING/DANGER 红黄绿） | `color_token_t` 枚举 21 项，深色主题 `dark_colors_lfb[]` / `dark_colors_8bpp[]` 已定义 | theme_api.h:35-60, theme.c | 100% |
| 深色主题（深蓝背景 + 蓝色强调 #4a9eff + 高对比浅文） | `THEME_MODE_DARK` 默认，`dark_colors_lfb[]` 21 项 | theme.c | 100% |
| 分辨率自适应缩放（g_sf / scale 1/2/3/4） | `theme_init(is_lfb, scale)` + `theme_get_scale_factor()` + 各查询按 g_sf 缩放 | theme_api.h:123, theme.c | 100% |
| 8bpp / LFB 双路径降级 | 全局 `gfx_is_lfb()` 分支遍布 shell/taskbar/window/wm，Theme API 8bpp 返回调色板索引 | 全模块 | 100% |
| 半透明圆角绘制原语（alpha 叠加 + AA） | `gfx_fill_round_rgb_alpha` / `gfx_fill_round_rgb_aa` / `gfx_round_rect_rgb_aa` | gfx.h | 100% |
| 合成器脏区域追踪 + 局部重绘 | `compositor_invalidate` / `compositor_merge` / `compositor_compose` / `compositor_has_dirty` | compositor.c, compositor.h | 100% |
| 双缓冲合成 + 翻页 | `compositor_flip` + `gfx_flip` | compositor.c:55 | 100% |
| 背景快照（毛玻璃前置） | `compositor_snapshot_backdrop` 已实现 LFB 路径 | compositor.h:63 | 100% |
| 窗口状态机（NORMAL/MINIMIZED/MAXIMIZED + 焦点 + z 序） | `app_t` 结构 + `wm_focus_top` / `wm_set_focus` / `wm_next_z` / `wm_get_drag` | window.h:36-49, window.c | 100% |
| 窗口生命周期（创建/销毁/移动/缩放/最小化/最大化/还原/关闭/聚焦） | `wm_constrain` / `wm_resize` / `wm_toggle_maximize` / `wm_focus_top` + wm.c 主循环 | window.h:62-66, wm.c | 100% |
| 窗口圆角/阴影/聚焦边框 | `wm_draw_window` 已绘制圆角、阴影、聚焦/非聚焦边框 | window.c | 75% |
| 窗口命中测试（HT_CLOSE/HT_MAX/HT_MIN/HT_TITLE/HT_CLIENT/HT_RESIZE_*） | `wm_hit_test` + `wm_round_rect_hit` | window.h:88-91, window.c | 100% |
| 窗口动画状态机（Open/Close/Minimize/Restore 几何插值） | `wm_window_anim_begin` / `wm_window_anim_get_geom` / `wm_window_anim_tick` / `wm_window_anim_cancel` | window.h:100-110, window.c | 100% |
| 顶栏绘制（半透明 + 左侧 FSOS + 右侧时钟） | `desktop_draw_topbar` + `desktop_topbar_h` 已被 gui_macos_style 实现激活 | shell.h:20-22, shell.c | 100% |
| 桌面图标右侧起排网格 | `desktop_icon_rect` 已被 gui_macos_style 改造为右侧起排 | shell.c | 100% |
| Dock 居中悬浮 + 放大效果 + 阴影 + 运行指示圆点 | `taskbar_draw` / `taskbar_hit_action` / `taskbar_get_rect` 已被 gui_macos_style 改造为 Dock | taskbar.c, taskbar.h | 100% |
| 窗口左上角红黄绿圆形控件 + 标题文字右侧 + 亚克力标题栏 | `wm_draw_window` + `wm_win_btn_x` 已被 gui_macos_style 改造 | window.c | 100% |
| 最大化几何避开顶栏 | `wm_toggle_maximize` + `wm_constrain` 已被 gui_macos_style 改造 | window.c | 100% |
| 动画系统（100~250ms / 非阻塞 / 可关闭 / 池容量 16） | `anim_create` / `anim_cancel` / `anim_tick` / `anim_get_progress` / `anim_set_enabled` | animation.h, animation.c | 100% |
| 8 种动画类型（Window Open/Close/Minimize/Restore + StartMenu Open/Close + Hover + ButtonPress） | `anim_type_t` 枚举 8 项 | animation.h:11-21 | 75% |
| 控件系统（14 控件类型 × 5 态 + 焦点管理器） | `control_t` + `control_init/draw/on_mouse/on_key` + `focus_manager_*` | control.h, control.c | 75% |
| 事件队列（鼠标/键盘 + 优先级分发） | `event_queue_push/pop/dispatch` + `PRIO_CTX_MENU/START_MENU/TASKBAR/WINDOW/DESKTOP/KEYBOARD` | event_queue.h, event_queue.c | 100% |
| 开始菜单（绘制 + 命中 + 网格布局 + 用户/电源） | `startmenu_draw` / `startmenu_on_key` / `startmenu_on_click` / `startmenu_footer_hit` | startmenu.h, startmenu.c | 75% |
| 侧边栏（系统浮动面板 + 展开/收起 + 命中） | `sidebar_draw` / `sidebar_on_click` / `sidebar_toggle` | sidebar.h, sidebar.c | 100% |
| 中英混排文本绘制 + 测量 + 截断 | `cjk_text` / `cjk_text_w` / `cjk_text_ellipsis` / `cjk_ui_text*` | cjk.h, cjk.c | 100% |
| 16x16 汉字 + 8x8 ASCII 字形 | `cjk_font.h` 9285 行字库 | cjk_font.h | 100% |
| 桌面壁纸（极光壁纸缩放 cover + 8bpp 渐变降级） | `desktop_draw_wallpaper` + `aurora_wallpaper.h` / `aurora_wallpaper_full.h` | shell.c, aurora_wallpaper*.h | 100% |
| 桌面右键上下文菜单 | `desktop_draw_context_menu` / `desktop_ctx_hit` / `desktop_ctx_execute` | shell.h:27-33, shell.c | 100% |
| 统一图标渲染器 | `icon_render_big` / `draw_icon` / `draw_icon_big` + `icon_palette_bg` | icon.h, icon.c | 100% |
| 应用回调契约（draw/on_key/on_mouse/on_tick/on_rmouse） | `app_t` 结构体回调签名固定 | window.h:36-49 | 100% |
| 图形安装器入口（weak symbol） | `installer_run` 已声明为 weak | installer.h, installer.c | 50% |
| 构建工具链（fsos.py build/verify/pack + 跨平台 host_platform.py） | `first/tools/fsos.py` + `host_platform.py` + `detect_host.cmake` | first/tools/ | 100% |
| 跨平台构建（Windows/macOS/Linux 产物等价） | cross_platform 特性已交付，`build_config.py` / `kernel_build.py` | first/tools/ | 100% |

### 1.1.2 需要扩展的功能（部分匹配，需在现有基础上改造）

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 模糊分级 Level 0/1/2/3 + 裸机默认 ≤1 | `theme_get_blur_radius` 当前仅返回 0 或 8 二档（LFB scale≥2 时 8，否则 0），无 4 级枚举 | 输出差异：存量 2 档；需求 4 级 + 裸机默认降级 + 运行时切换。 | 新增 `blur_level_t` 枚举 + `theme_get_blur_level` / `theme_set_blur_level`；`theme_get_blur_radius` 改为按 level 返回 0/0/4/8。 |
| 主题模式切换（深色/浅色） | `theme_set_mode` / `theme_get_mode` 已声明，但浅色主题色板未完整定义 | 输出差异：浅色主题色板缺失。 | 在 theme.c 新增 `light_colors_lfb[]` / `light_colors_8bpp[]`，`theme_get_color` 按 `g_mode` 分支。 |
| 动画类型扩展（Launcher Open/Close + DockMagnification + SnapPreview） | `anim_type_t` 仅 8 项，缺 Launcher/Dock/Snap | 输出差异：缺 3 种动画类型。 | `anim_type_t` 追加 `ANIM_LAUNCHER_OPEN/CLOSE` / `ANIM_DOCK_MAGNIFY` / `ANIM_SNAP_PREVIEW`，animation.c 池容量评估提升。 |
| 动画降低模式（reduced） | `anim_set_enabled` 仅开关，无 reduced 档 | 输出差异：缺 reduced 时长缩短/效果简化。 | 新增 `anim_set_reduced(int)` + `anim_get_reduced`，`anim_create` 时长按 reduced 缩半。 |
| 控件类型补齐（TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 已声明但实现可能不完整） | `control_type_t` 已含 19 项枚举，但 TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 的 `control_draw` 分支可能为占位 | 输出差异：部分控件绘制/事件分支未完整。 | 在 control.c 补齐上述控件的 draw/on_mouse/on_key 分支，复用 Theme 令牌。 |
| 窗口 Snap（左/右半屏 + 四角四分之一 + 顶部最大化 + 预览） | `wm_constrain` 仅边界钳制，无 Snap 触发与预览 | 输出差异：存量无 Snap 状态机与预览绘制。 | 新增 `win_snap.h/c`：`win_snap_on_drag` / `win_snap_preview_draw` / `win_snap_commit`；`app_t` 新增 `snap_region` 字段（向后兼容）。 |
| Launcher（Spotlight + Launchpad + Start 混合） | `startmenu` 仅 Start 形态，无 Spotlight 搜索框与 Launchpad 全屏网格 | 输出差异：缺 Spotlight 与 Launchpad 形态。 | 新增 `launcher.h/c`：`launcher_open(mode)` / `launcher_draw` / `launcher_on_key` / `launcher_on_click`；复用 startmenu 的 Start 形态作为子模块。 |
| 字体统一接口（font_measure_text / font_draw_text） | `cjk_text_w` / `cjk_text` / `cjk_ui_text*` 已有但分散，无统一 font_* 命名 | 输出差异：缺统一命名入口与 Glyph Cache。 | 新增 `font.h/c`：`font_measure_text` 委托 `cjk_text_w`，`font_draw_text` 委托 `cjk_ui_text`；新增 Glyph Cache（哈希表 + LRU）。 |
| Glyph Cache | 无独立字形位图缓存，每帧重新光栅化 | 输出差异：缺缓存。 | 新增 `glyph_cache.h/c`：键 = (codepoint, size, fg)，值 = 位图，LRU 淘汰，容量按内存预算限定。 |
| Surface Cache | `compositor_snapshot_backdrop` 已有背景快照，但无静态窗口/面板合成表面缓存 | 输出差异：缺静态表面缓存。 | compositor.c 新增 `surface_cache.h/c`：键 = 窗口/面板 ID + 几何，值 = 合成位图，脏时失效。 |
| 文件管理器统一布局（Sidebar/Toolbar/Breadcrumb/Content/StatusBar/ContextMenu/Dialog） | `filemgr.c` 356 行已有基础功能，但布局可能未完全统一 | 输出差异：布局未完全采用统一控件。 | 改造 filemgr.c 使用 control.h 控件 + Theme 令牌，新增 Sidebar/Toolbar/Breadcrumb 区。 |
| 编辑器多 Tab + Modified Indicator + UTF-8 + Undo/Redo | `editor.c` 608 行已有编辑功能，多 Tab/Undo/Redo 可能不完整 | 输出差异：多 Tab/Undo/Redo/编码可能缺失。 | 改造 editor.c：新增 TabBar + Modified 标记 + Undo/Redo 栈 + UTF-8 读写。 |
| 终端多 Tab + 统一布局 | `terminal.c` 1198 行已有终端，多 Tab 可能不完整 | 输出差异：多 Tab 缺失。 | 改造 terminal.c：新增 TabBar + 多 shell 会话。 |
| DevStudio/TaskMgr/Settings 统一视觉 | `devstudio.c` 686 行 / `taskmgr.c` 295 行已有功能，视觉可能未统一 | 输出差异：视觉未完全统一。 | 改造使用 control.h 控件 + Theme 令牌；Settings 新增 Sidebar+Content 布局。 |
| 安装/更新/卸载完整流程（版本检查/下载/校验/备份/回滚/进度） | `installer.c` 548 行已有图形安装向导，但更新/卸载/校验/回滚可能不完整 | 输出差异：更新/卸载/校验/回滚缺失。 | 扩展 installer.c：新增 `updater.h/c` + `uninstaller.h/c`，实现版本检查/下载/校验/备份/回滚状态机。 |
| Command Key Mapping（macOS Cmd / Win/Linux Ctrl） | 输入系统无 Command 键映射 | 输出差异：缺映射。 | event_queue.c 新增 `event_map_command_key` 按 `host_platform` 返回 Cmd/Ctrl。 |

### 1.1.3 需要新增的功能或接口（存量代码完全无对应实现）

按业务模块分组：

**A. 平台抽象层（platform/ 新目录）**
- **Path API**：`path_join` / `path_normalize` / `path_get_home` / `path_get_temp` / `path_get_separator` / `path_is_absolute`。输入：原始路径串；输出：规范化路径。核心逻辑：按 `host_platform` 选择分隔符（Win `\` / 其他 `/`），消解 `.` 与 `..`。
- **Platform API**：`platform_open_file` / `platform_save_file` / `platform_launch_process` / `platform_clipboard_get` / `platform_clipboard_set` / `platform_notify` / `platform_get_env`。输入：操作参数；输出：操作结果/错误码。核心逻辑：按宿主桥接原生能力（Win `ShellExecute` / macOS `open` / Linux `xdg-open` / FSOS 内核直接调用）。
- **Permission API**：`permission_request` / `permission_check`。输入：权限类型；输出：授予/拒绝。核心逻辑：Win UAC / macOS Sandbox / Linux sudo / FSOS 直接授予（裸机 root）。
- 依赖：`host_platform.py` / `detect_host.cmake` 已有宿主探测成果复用。

**B. Window Snap（win_snap.h/c 新模块）**
- **Snap 触发**：`win_snap_on_drag(app_t* a, int mx, int my)`。输入：拖动中窗口与鼠标坐标；输出：触发的 Snap 区域枚举（none/left_half/right_half/top_half/quarter_*）。核心逻辑：鼠标进入屏幕边缘 8px 触发区时返回对应区域。
- **Snap 预览绘制**：`win_snap_preview_draw(int region)`。输入：Snap 区域；输出：半透明预览矩形。核心逻辑：按区域计算预览几何 + 半透明填充。
- **Snap 提交**：`win_snap_commit(app_t* a, int region)`。输入：窗口与区域；输出：窗口几何贴靠。核心逻辑：保存原几何至 ox/oy/ow/oh，按区域设置新几何。
- 依赖：`app_t` 新增 `snap_region` 字段（向后兼容，默认 none）；`wm_constrain` 在 Snap 状态下跳过边界钳制。

**C. Launcher（launcher.h/c 新模块）**
- **Launcher 打开**：`launcher_open(launcher_mode_t mode)`。输入：模式（spotlight/launchpad/start）；输出：Launcher 展开。核心逻辑：按模式切换面板形态，启动展开动画。
- **Launcher 绘制**：`launcher_draw(int mx, int my)`。输入：鼠标坐标；输出：面板画面。核心逻辑：按当前模式绘制 Spotlight 搜索框 / Launchpad 全屏网格 / Start 分区菜单。
- **Launcher 事件**：`launcher_on_key(int key)` / `launcher_on_click(int mx, int my)`。输入：键盘/鼠标；输出：消费标志。核心逻辑：键盘导航 + 实时搜索过滤 + 启动目标。
- 依赖：复用 `startmenu` 的 Start 形态作为子模块；复用 `control.h` 的 TextBox/ListView 控件；复用 `anim_create` 展开动画。

**D. 字体基础设施（font.h/c + glyph_cache.h/c 新模块）**
- **统一字体接口**：`font_measure_text(const char* s)` / `font_draw_text(int x, int y, const char* s, ...)`。委托 `cjk_*` 但提供统一命名与 Glyph Cache 加速。
- **Glyph Cache**：`glyph_cache_get(uint32_t cp, int size, uint8_t fg)` / `glyph_cache_put(...)` / `glyph_cache_clear()`。核心逻辑：哈希表（键 = cp × size × fg）+ LRU 淘汰，容量按内存预算限定（8bpp ≤ 512KB / LFB ≤ 2MB）。
- 依赖：复用 `cjk_font.h` 字形数据，不重造字形。

**E. Surface Cache（surface_cache.h/c 新模块）**
- **Surface 缓存**：`surface_cache_get(int id, const rect_t* geom)` / `surface_cache_put(...)` / `surface_cache_invalidate(int id)`。核心逻辑：键 = 窗口/面板 ID + 几何哈希，值 = 合成位图；窗口移动/缩放/内容变化时失效。
- 依赖：扩展 compositor.c 在合成静态窗口前查询缓存。

**F. 更新器/卸载器（updater.h/c + uninstaller.h/c 新模块）**
- **版本检查**：`updater_check_version(...)`。输入：当前版本；输出：最新版本 + 是否可更新。核心逻辑：复用网络栈或宿主能力查询。
- **下载与校验**：`updater_download(...)` / `updater_verify(...)`。核心逻辑：下载至临时目录 + 校验签名/哈希。
- **备份与回滚**：`updater_backup(...)` / `updater_rollback(...)`。核心逻辑：复制当前版本至备份目录 + 失败时恢复。
- **更新状态机**：check → download → verify → backup → install → verify_install → done/failed/rollback。
- **卸载**：`uninstaller_run(...)` / `uninstaller_complete(...)`。核心逻辑：清理程序文件 + 保留用户文档/配置。
- 依赖：`permission_request` 提权；`platform_*` 跨平台能力；`installer.c` 既有图形向导复用。

**G. 主题模糊分级扩展（theme.c / theme_api.h 扩展）**
- 新增 `blur_level_t` 枚举（BLUR_LEVEL_0/1/2/3）+ `theme_get_blur_level` / `theme_set_blur_level`。
- `theme_get_blur_radius` 改为按 level 返回（0/0/4/8），裸机默认 BLUR_LEVEL_1。

**H. Legacy Compatibility Layer（legacy_compat.h/c 新模块）**
- 旧 GUI API（`gui.h` 的 `gui_title_bar` / `gui_button` / `gui_textbox` / `gui_dialog_*`）委托至新 Control System + Theme API，旧应用不修改即可运行。
- 核心逻辑：`gui_button` → `control_init(CTRL_BUTTON)` + `control_draw`；`gui_textbox` → `control_init(CTRL_TEXTBOX)` + `control_draw`；`gui_dialog_*` → `control_init(CTRL_DIALOG)` + 模态循环。

## 1.2 存量功能详细分析

### 1.2.1 Theme API（theme.c / theme_api.h）

**接口契约**
- `theme_init(int is_lfb, int scale)` → void：初始化主题，设置 `g_is_lfb` / `g_sf` / `g_mode=THEME_MODE_DARK`。无异常。
- `theme_get_color(color_token_t)` → `uint32_t`：LFB 返回 `0x00RRGGBB` 真彩；8bpp 返回调色板索引（语义由调用方按 `gfx_is_lfb()` 判断）。越界返回 0。
- `theme_get_color_idx(color_token_t)` → `uint8_t`：始终返回调色板索引，LFB 时将真彩量化至最接近索引。
- `theme_get_radius(radius_token_t)` → int：返回基础值 × `g_sf`（窗口/面板 12 / 控件 6 / 菜单 8）。
- `theme_get_padding(padding_token_t)` → int：返回基础值 × `g_sf`（UNIT 2 / SM 6 / MD 14 / LG 18 / CTRL 6 / PANEL 16）。
- `theme_get_metric(metric_token_t)` → int：按 `gfx_height()>=900` 分高低分辨率档返回标题栏/任务栏/Dock/顶栏/控件度量（不乘 g_sf，与 radius/padding 策略不同）。
- `theme_get_blur_radius()` → int：当前 LFB 且 scale≥2 时返回 8，否则 0（仅 2 档，需扩展为 4 级）。
- `theme_get_anim_duration(anim_token_t)` → int：返回 ms，0 表示动画关闭。

**业务规则**
- 默认深色主题（`THEME_MODE_DARK`），`g_sf` 在 LFB 恒为 1（原生放大由 `gfx_scale` 负责），8bpp 在 scale≥3 时为 2。
- 颜色令牌 21 项已覆盖背景/前景/强调/边框/阴影/状态色，包含 `COLOR_DANGER`(红 #F44336) / `COLOR_WARNING`(橙 #FF9800) / `COLOR_SUCCESS`(绿 #4CAF50)，窗口控件红黄绿直接复用。
- 度量令牌 17 项（gui_macos_style 已扩展 11 项 Dock/顶栏/控件度量）。

**扩展点**
- `color_token_t` / `metric_token_t` / `anim_token_t` 枚举可追加新令牌 ID，对应查询函数 switch 扩展分支即可，不影响既有调用（向后兼容）。
- 新增 `blur_level_t` 枚举与 `theme_get_blur_level` / `theme_set_blur_level`，`theme_get_blur_radius` 改为按 level 返回。
- 新增 `light_colors_lfb[]` / `light_colors_8bpp[]` 浅色主题色板，`theme_get_color` 按 `g_mode` 分支。

**约束**
- `theme_get_metric` 返回值未乘 `g_sf`（与 radius/padding 不同），新增度量令牌需保持一致：沿用"按分辨率分档"策略。
- 主题切换需在帧间隙进行，避免绘制中切换导致颜色不一致；切换后 `compositor_invalidate_all` 全屏重绘。

### 1.2.2 窗口管理器（window.c / window.h + wm.c 主循环）

**接口契约**
- `wm_draw_window(app_t* a, int focused)` → void：绘制单窗口（阴影 + 圆角标题栏 + 红黄绿控件 + 标题文字 + 客户区裁剪回调）。
- `wm_hit_test(app_t* a, int mx, int my, int* what)` → int：命中测试，`*what` 填充 HT_* 枚举。
- `wm_win_btn_x(app_t* a, int btn)` → int：控件 X 坐标（已被 gui_macos_style 改为左侧公式，btn=0 close 红 / 1 min 黄 / 2 max 绿）。
- `wm_constrain(app_t* a)` → void：边界钳制（已被 gui_macos_style 改为上界避开顶栏）。
- `wm_toggle_maximize(app_t* a)` → void：最大化/还原切换（已被 gui_macos_style 改为上界避开顶栏）。
- `wm_window_anim_begin/get_geom/tick/cancel`：窗口几何动画状态机。
- wm.c 主循环（1110 行）：`wm_draw_all` / `wm_inval_motion` / `wm_layout_init` / `wm_launch_app` + 事件分发 + 拖动/Snap 处理。

**业务规则**
- 窗口状态：`open` / `minimized` / `maximized` + `ox/oy/ow/oh` 原几何 + `z` 序。
- 焦点：`g_focus` 唯一，点击窗口/Dock 图标提升 z 并设焦点。
- 命中：标题栏区遍历 3 控件 `wm_win_btn_x` 命中，未命中控件则 HT_TITLE；客户区 HT_CLIENT；边缘 HT_RESIZE_*。
- 最大化：`a->x=0; a->y=desktop_topbar_h(); a->w=VGA_W; a->h=WM_TASKBAR_Y - desktop_topbar_h()`，无圆角无阴影。

**扩展点**
- `app_t` 结构体可追加 `snap_region` 字段（向后兼容，默认 none），用于 Snap 状态。
- `wm_hit_test` 可扩展 `HT_SNAP_ZONE` 命中类型用于 Snap 触发区。
- wm.c 主循环的拖动处理段可插入 `win_snap_on_drag` 调用。

**约束**
- `HT_CLOSE`/`HT_MAX`/`HT_MIN` 命中语义不可变（wm.c 主循环按此分发）。
- `app_t` 回调契约（draw/on_key/on_mouse/on_tick/on_rmouse）签名不可变。
- `g_app[NAPP]` 数组定义在 wm.c，NAPP=10 上限不可变（除非同步改 wm.c 全部引用）。

### 1.2.3 合成器（compositor.c / compositor.h）

**接口契约**
- `compositor_init(draw_callback_t draw_all)` → void：注册全屏绘制回调。
- `compositor_invalidate(int x, int y, int w, int h)` → void：标记矩形脏。
- `compositor_invalidate_all()` → void：全屏脏。
- `compositor_has_dirty()` → int：查询是否有脏区域。
- `compositor_get_regions(rect_t* out, int max_count)` → int：获取脏区域列表。
- `compositor_merge()` → void：合并相邻脏区域（间距 ≤ 20px）。
- `compositor_compose()` → void：遍历脏区域调用绘制回调。
- `compositor_flip()` → void：翻页上屏。
- `compositor_snapshot_backdrop(int x0, int y0, int x1, int y1, uint8_t* dst)` → void：背景快照（毛玻璃前置）。

**业务规则**
- 脏区域上限 `DIRTY_REGION_MAX=32`，超限时退化为全屏重绘。
- 合并策略：按 x 排序，相邻间距 ≤ 20px 合并。
- 双缓冲：所有绘制经后台缓冲，`compositor_flip` 单次翻页。

**扩展点**
- 可新增 Surface Cache 集成：合成静态窗口前查询缓存，命中则直接 blit，未命中则合成后存入缓存。
- 动画推进产生的脏区域可经 `compositor_invalidate` 合并入帧脏集合。

**约束**
- 脏区域容量 32 不可变（除非同步改 compositor.c 数组定义）；超限退化策略保留。
- `compositor_snapshot_backdrop` 仅 LFB 路径有效，8bpp 为空操作。

### 1.2.4 控件系统（control.c / control.h）

**接口契约**
- `control_init(control_t* c, control_type_t type, int id, int x, int y, int w, int h, const char* text)` → void。
- `control_set_state` / `control_set_enabled` / `control_get_state`：状态管理。
- `control_draw(control_t* c)` → void：按 type + state 绘制。
- `control_on_mouse(control_t* c, int mx, int my, int ldown)` → int：返回 1=消费。
- `control_on_key(control_t* c, int key)` → int：返回 1=消费。
- `control_bind_text` / `control_bind_items`：绑定文本/列表数据。
- `focus_manager_init/add/remove/next/prev/get/clear`：焦点管理器（Tab/Shift+Tab）。
- `gui_clipboard_set` / `gui_clipboard_get`：剪贴板。

**业务规则**
- 19 项控件类型枚举（含 TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog）。
- 5 态状态机（NORMAL/HOVER/PRESSED/FOCUSED/DISABLED），各态视觉由 Theme 令牌驱动。
- 焦点管理器：Tab 下一焦点 / Shift+Tab 上一焦点。

**扩展点**
- 部分控件（TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog）的 draw/on_mouse/on_key 分支可能为占位，需补齐实现。
- 新增控件类型追加枚举即可，向后兼容。

**约束**
- `control_t` 结构体字段不可删改（既有应用引用），仅可追加字段。
- 焦点管理器全局唯一，控件注册/注销需在创建/销毁时同步。

### 1.2.5 动画系统（animation.c / animation.h）

**接口契约**
- `anim_init()` → void。
- `anim_create(anim_type_t type, int duration_ms)` → `anim_id_t`：创建实例，返回 ID（ANIM_INVALID 表示池满）。
- `anim_cancel(anim_id_t id)` → void。
- `anim_tick()` → int：推进所有实例，返回 1=有活跃。
- `anim_is_active(anim_id_t id)` → int。
- `anim_get_progress(anim_id_t id)` → int：返回 0..1000 定点数。
- `anim_set_enabled(int enabled)` / `anim_get_enabled()`：全局开关。

**业务规则**
- 时长钳制 100..250ms。
- 池容量 `ANIM_POOL_SIZE=16`，池满返回 ANIM_INVALID。
- 定点数插值避免浮点。

**扩展点**
- `anim_type_t` 追加 `ANIM_LAUNCHER_OPEN/CLOSE` / `ANIM_DOCK_MAGNIFY` / `ANIM_SNAP_PREVIEW` 即可。
- 新增 `anim_set_reduced(int)` / `anim_get_reduced()`：reduced 模式下时长缩半。

**约束**
- 池容量 16，需评估 Launcher/Dock/Snap 同时活跃时是否足够；不足时提升至 24 或 32。
- 动画推进必须合并入脏帧判定，动画结束必须停止重绘（避免 CPU 占用）。

### 1.2.6 事件队列（event_queue.c / event_queue.h）

**接口契约**
- `event_queue_init()` → void。
- `event_queue_register_handler(event_priority_t prio, event_handler_fn fn)` → void。
- `event_queue_push(const gui_event_t* ev)` → void：满时丢弃最旧。
- `event_queue_pop(gui_event_t* out)` → int。
- `event_queue_poll_from_drivers()` → int：从 kb/mouse 驱动采集。
- `event_queue_dispatch()` → void：按优先级分发。
- `event_queue_sync_mouse()` → void：重置鼠标边沿基线。

**业务规则**
- 容量 `EVENT_QUEUE_SIZE=64` 环形缓冲。
- 优先级：CTX_MENU > START_MENU > TASKBAR > WINDOW > DESKTOP > KEYBOARD。
- 处理器返回 1=消费（停止向低优先级传递），0=未消费。

**扩展点**
- 新增 `PRIO_LAUNCHER` 优先级（介于 CTX_MENU 与 START_MENU 之间）。
- 新增 `event_map_command_key(int key)`：按宿主映射 Cmd/Ctrl。

**约束**
- 容量 64 不可变；优先级枚举追加需同步 dispatch 逻辑。

### 1.2.7 字体系统（cjk.c / cjk.h / cjk_font.h）

**接口契约**
- `cjk_text_w(const char* s)` → int：测量像素宽度（ASCII 8px / 汉字 16px）。
- `cjk_text(int x, int y, const char* s, uint8_t fg, uint8_t bg)` → void：8bpp 后台缓冲绘制。
- `cjk_text_ellipsis(int x, int y, const char* s, int max_w, uint8_t fg, uint8_t bg)` → int：截断 + ".."。
- `cjk_ui_text_w` / `cjk_ui_text` / `cjk_ui_text_over` / `cjk_ui_text_ellipsis*`：现代 UI 文本（16x16 字形 + gfx 原生缩放）。
- `cjk_is_cjk(uint32_t cp)` → int：判断字符是否 CJK。

**业务规则**
- ASCII 用引导器装入的 8x8 VGA 字体；汉字用 16x16（cjk_font.h 9285 行字库，由 `tools/gen_cjk_font.py` 生成）。
- Shell/UI 使用 24x24 源字库经 gfx 原生缩放。
- UTF-8 解码：ASCII 1 字节 / 汉字 3 字节。

**扩展点**
- 新增 `font.h/c` 统一入口：`font_measure_text` 委托 `cjk_text_w`，`font_draw_text` 委托 `cjk_ui_text`。
- 新增 `glyph_cache.h/c`：缓存已光栅化字形位图，键 = (cp, size, fg)，LRU 淘汰。

**约束**
- 字形数据 `cjk_font.h` 不重造，仅优化呈现与宽度计算。
- 缺失字符以占位符 □ 替代，不乱码崩溃。

### 1.2.8 桌面外壳（shell.c / shell.h）

**接口契约**
- `desktop_draw_wallpaper()` → void：壁纸绘制（极光缩放 cover + 8bpp 渐变降级）。
- `desktop_draw_topbar()` → void：顶栏绘制（已被 gui_macos_style 实现激活）。
- `desktop_topbar_h()` → int：顶栏高度（返回 `theme_get_metric(METRIC_TOPBAR_HEIGHT)`）。
- `desktop_topbar_cluster_x()` → int：顶栏右侧状态簇左边界。
- `desktop_icon_rect(int i, int* x, int* y, int* w, int* h)` → void：图标矩形（已被 gui_macos_style 改为右侧起排）。
- `desktop_draw_icons(int mx, int my)` → void：图标绘制 + 悬停/选中高亮。
- `desktop_icon_hit(int mx, int my)` → int：图标命中。
- `desktop_draw_context_menu` / `desktop_ctx_hit` / `desktop_ctx_execute`：右键菜单。
- `desktop_poweroff` / `desktop_reboot`：电源操作。

**业务规则**
- 壁纸：`aurora_wallpaper.h` (2041 行) + `aurora_wallpaper_full.h` (32411 行) 内嵌极光壁纸数据。
- 顶栏：半透明亚克力 + 左侧 FSOS + 右侧时钟 + 状态指示。
- 图标：右侧起排网格，cellw=96 / cellh=90（高分辨率），选中圆角高亮。
- 右键菜单：打开终端/文件管理器/刷新/关于/关机/重启。

**扩展点**
- `desktop_draw_topbar` 可扩展状态指示（网络/音量/电池）。
- 右键菜单项可经 Control System 的 ContextMenu 控件统一。

**约束**
- `desktop_topbar_h` 返回值联动 `wm_layout_init` / `wm_inval_motion` / `wm_toggle_maximize`，不可随意变更。
- `g_icons[]` / `g_nicon` 数据定义在 wm.c，图标集合不变。

### 1.2.9 Dock / 任务栏（taskbar.c / taskbar.h）

**接口契约**
- `taskbar_init()` → void。
- `taskbar_draw(int mx, int my)` → void：绘制 Dock（已被 gui_macos_style 改造为居中悬浮 + 放大 + 阴影）。
- `taskbar_hit_action(int mx, int my)` → int：返回命中动作 ID。
- `taskbar_get_rect(int* x, int* y, int* w, int* h)` → void：返回 Dock 实际矩形（居中悬浮，非全宽）。
- `taskbar_feedback(int action)` → void：动作反馈动画。
- `rtc_update()` → void：RTC 时钟刷新。

**业务规则**
- Dock 居中悬浮：底部居中，左右留壁纸边距。
- 内容：固定应用 + 运行应用，固定区在前，运行区在后。
- 放大效果：鼠标悬停图标放大 ≥1.5 倍，复用 `hover_anim` (ANIM_HOVER 120ms)。
- 运行指示：`g_app[act].open` 时图标底部绘制圆点。
- 时钟迁移至顶栏，Dock 不显示时钟/托盘。

**扩展点**
- 放大效果可扩展相邻图标连带渐变（按距离悬停图标的索引差衰减）。
- Dock 内容可经配置文件定制固定应用列表。

**约束**
- `taskbar_get_rect` 被 wm.c workarea 计算与局部重绘热区引用，返回 Dock 实际矩形。
- macOS 风格中窗口最大化下边界贴屏底，Dock 悬浮于窗口之上。

### 1.2.10 安装器（installer.c / installer.h）

**接口契约**
-
**业务规则**
- 两遍链接：第一遍 weak 解析为 NULL，第二遍提供真实定义。
- 内嵌镜像 + 安装向导 + 写入硬盘 + 重启。

**扩展点**
- 新增 `updater.h/c`：版本检查/下载/校验/备份/回滚状态机。
- 新增 `uninstaller.h/c`：卸载 + 完全卸载。
- 复用既有图形向导 UI。

**约束**
- weak symbol 机制保留，不破坏两遍链接。
- 更新/卸载必须经 `permission_request` 提权。

### 1.2.11 构建工具链（first/tools/）

**接口契约**
- `python first/tools/fsos.py build`：构建。
- `python first/tools/fsos.py verify --timeout 25 --no-gdb`：验证。
- `python first/tools/fsos.py pack`：打包。
 `installer_run()` → void（weak symbol）：若目标盘未安装标记，进入图形安装向导。
- `host_platform.py` / `detect_host.cmake`：宿主平台探测。
- `build_config.py` / `kernel_build.py`：构建配置与内核构建。
- `build_iso.py` / `make_iso.py`：ISO 打包。
- `verify_boot.py` / `verify_gui.py` / `verify_runtime.py` / `verify_languages.py`：验证脚本。

**业务规则**
- 跨平台构建：Windows/macOS/Linux 三平台产物等价（cross_platform 特性成果）。
- 启动哨兵 `FSOS_BOOT_OK` 验证。

**扩展点**
- 新增 PAL 构建配置：按宿主选择 PAL 实现源文件（platform/host_win.c / host_mac.c / host_linux.c / host_fsos.c）。
- 新增安装包打包：Windows MSI / macOS DMG / Linux AppImage / FSOS ISO。

**约束**
- 构建命令不变，仅扩展构建配置。
- 裸机路径优先优化，宿主兼容代码不影响裸机性能。
---

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

```plantuml
@startuml
skinparam rectangle {
    BackgroundColor #EEF3FF
    BorderColor #4470C4
}
skinparam shadowing false

rectangle "FSOS GUI Framework (gui_full_upgrade)" as GUI #D6E4FF {
    rectangle "FSOS Design System\n(Theme API + BlurLevel)" as Theme
    rectangle "Font System\n(font_* + Glyph Cache)" as Font
    rectangle "Window Manager\n(+Snap + win_snap)" as WM
    rectangle "Compositor\n(Dirty Region + Surface Cache)" as Comp
    rectangle "Desktop Shell\n(顶栏+图标+壁纸+右键菜单)" as Shell
    rectangle "Dock/Taskbar Hybrid" as Dock
    rectangle "Launcher\n(Spotlight+Launchpad+Start)" as Launch
    rectangle "Animation System\n(+Launcher/Dock/Snap 类型)" as Anim
    rectangle "Control System\n(补齐 TextArea/TreeView/Menu/Dialog)" as Ctrl
    rectangle "Input System\n(+Command Key Mapping)" as Input
    rectangle "Platform Abstraction Layer\n(platform/ 新目录)" as PAL
    rectangle "Installer/Updater/Uninstaller" as Inst
    rectangle "Legacy Compat Layer" as Legacy
}

actor "普通用户" as User
actor "管理员用户" as Admin
actor "应用开发者" as Dev
actor "跨平台构建者" as Builder

rectangle "显示适配器\n(QEMU/VMware/物理)" as Display
rectangle "内核\n鼠标/键盘驱动" as Drv
rectangle "RTC" as Rtc
rectangle "文件系统" as FS
rectangle "既有应用\n(app_t 回调不变)" as Apps
rectangle "既有特性成果\n(gui_framework/macos_style/...)" as LegacyFeat
rectangle "宿主操作系统\n(Win/macOS/Linux)" as Host
rectangle "构建工具链\n(fsos.py + cross_platform)" as Toolchain

User --> GUI : 鼠标/键盘
Admin --> GUI : 管理/安装/更新
Dev --> Theme : 调用设计令牌
Dev --> Ctrl : 使用控件
Dev --> PAL : 跨平台 API
Builder --> Inst : 构建/打包
Builder --> Toolchain : 调度

GUI --> Display : 合成帧上屏
Drv --> Input : 原始事件
Rtc --> Shell : 当前时间
FS --> Apps : 文件数据
Apps --> WM : 注册窗口回调
LegacyFeat --> Theme : 复用视觉参数
PAL --> Host : 调用宿主能力
Inst --> Toolchain : 产出安装包
Legacy --> Apps : 旧 API 委托新控件
@enduml
```

**交互说明**
- 上游调用方：桌面用户（鼠标/键盘）→ Input System → Event Queue → WM 主循环 → 分发至 Shell/Dock/Launcher/Win/Ctrl 绘制。
- 下游依赖：所有绘制模块依赖 `gfx/vga` 渲染原语（不修改）与 `theme.c` 令牌查询；PAL 依赖 `host_platform` 探测宿主。
- 模块间通信：均为同步函数调用，无跨进程通信；Event Queue 经优先级分发消费/冒泡。
- 调用频率：`taskbar_draw` / `desktop_draw_topbar` / `wm_draw_window` / `launcher_draw` 每帧调用（局部重绘时按脏区裁剪跳过）；`anim_tick` 每帧推进；`compositor_compose` 每帧合成脏区。

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam shadowing false

package "GUI 子系统 (first/user/)" {
    component "theme.c [扩展]\nBlurLevel 4 级 + 浅色主题" as Theme
    component "font.h/c [新增]\nfont_measure_text/font_draw_text" as Font
    component "glyph_cache.h/c [新增]\nLRU 字形缓存" as GlyphCache
    component "window.c [扩展]\n+snap_region 字段" as Win
    component "win_snap.h/c [新增]\nSnap 触发/预览/提交" as Snap
    component "wm.c [扩展]\n主循环插入 Snap/Launcher 分发" as Wm
    component "compositor.c [扩展]\n+Surface Cache 集成" as Comp
    component "surface_cache.h/c [新增]\n静态表面缓存" as SurfCache
    component "shell.c [复用]\n顶栏/图标/壁纸/右键菜单" as Shell
    component "taskbar.c [复用]\nDock 居中悬浮+放大" as Dock
    component "launcher.h/c [新增]\nSpotlight+Launchpad+Start" as Launch
    component "startmenu.c [复用]\nStart 形态子模块" as Start
    component "animation.c [扩展]\n+Launcher/Dock/Snap 类型 + reduced" as Anim
    component "control.c [扩展]\n补齐 TextArea/TreeView/Menu/Dialog" as Ctrl
    component "event_queue.c [扩展]\n+PRIO_LAUNCHER + Command Key" as Eq
    component "cjk.c [复用]\n中英混排" as Cjk
    component "icon.c [复用]\n统一图标渲染" as Icon
    component "legacy_compat.h/c [新增]\n旧 GUI API 委托" as Legacy
    component "gui.c [改造]\n委托至 control.h" as Gui
}

package "应用层 (first/user/)" {
    component "filemgr.c [改造]\nSidebar+Toolbar+Breadcrumb" as FileMgr
    component "editor.c [改造]\n多 Tab+Undo/Redo+UTF-8" as Editor
    component "terminal.c [改造]\n多 Tab" as Terminal
    component "devstudio.c [改造]\n统一控件" as DevStudio
    component "taskmgr.c [改造]\n统一控件" as TaskMgr
    component "settings [新增/改造]\nSidebar+Content" as Settings
}

package "平台抽象层 (first/platform/ 新目录)" {
    component "path.h/c\npath_join/normalize/get_home" as Path
    component "platform.h/c\nopen_file/launch/clipboard/notify" as Platform
    component "permission.h/c\nrequest/check" as Permission
    component "host_fsos.c\n裸机原生实现" as HostFsos
    component "host_win.c\nWindows 桥接" as HostWin
    component "host_mac.c\nmacOS 桥接" as HostMac
    component "host_linux.c\nLinux 桥接" as HostLinux
}

package "安装/更新/卸载 (first/user/)" {
    component "installer.c [扩展]\n图形向导" as Installer
    component "updater.h/c [新增]\n版本检查/下载/校验/备份/回滚" as Updater
    component "uninstaller.h/c [新增]\n卸载/完全卸载" as Uninstaller
}

Theme --> Win : theme_get_metric\ntheme_get_blur_level
Theme --> Dock : theme_get_metric
Theme --> Shell : theme_get_metric
Theme --> Ctrl : theme_get_color/radius/padding
Font --> Cjk : 委托 cjk_*
GlyphCache --> Font : 加速字形查询
Snap --> Win : snap_region 字段
Snap --> Wm : 主循环拖动插入
Wm --> Win : wm_draw_window/wm_hit_test
Wm --> Dock : taskbar_draw/get_rect
Wm --> Shell : desktop_topbar_h/draw_topbar
Wm --> Launch : launcher_draw/on_key/on_click
Wm --> Comp : compositor_invalidate/compose
Comp --> SurfCache : 静态表面查询
Launch --> Start : Start 形态子模块
Launch --> Ctrl : TextBox/ListView 控件
Launch --> Anim : 展开动画
Anim --> Comp : 动画区域标记脏
Eq --> Wm : 分发事件
Eq --> Launch : PRIO_LAUNCHER
Legacy --> Ctrl : gui_button→CTRL_BUTTON
Gui --> Ctrl : 委托
FileMgr --> Ctrl : 使用控件
FileMgr --> Theme : 令牌
Editor --> Ctrl : TabBar/StatusBar
Terminal --> Ctrl : TabBar
DevStudio --> Ctrl : 统一控件
TaskMgr --> Ctrl : 统一控件
Settings --> Ctrl : Sidebar+Content
Path --> Platform : 路径操作
Platform --> HostFsos : 裸机
Platform --> HostWin : Windows
Platform --> HostMac : macOS
Platform --> HostLinux : Linux
Permission --> Platform : 提权
Installer --> Permission : 提权
Installer --> Platform : 跨平台
Updater --> Installer : 复用向导
Updater --> Permission : 提权
@enduml
```

**模块职责**
- **theme.c [扩展]**：模糊分级 4 级 + 浅色主题色板 + 新增度量/动画令牌。
- **font.h/c [新增]**：统一字体接口，委托 cjk_* + Glyph Cache 加速。
- **glyph_cache.h/c [新增]**：字形位图 LRU 缓存。
- **window.c [扩展]**：app_t 新增 snap_region 字段；wm_constrain 在 Snap 状态下跳过钳制。
- **win_snap.h/c [新增]**：Snap 触发/预览/提交状态机。
- **wm.c [扩展]**：主循环插入 Snap 拖动检测与 Launcher 事件分发。
- **compositor.c [扩展]**：合成静态窗口前查询 Surface Cache。
- **surface_cache.h/c [新增]**：静态窗口/面板合成表面缓存。
- **shell.c / taskbar.c [复用]**：gui_macos_style 已交付，本期复用。
- **launcher.h/c [新增]**：Spotlight + Launchpad + Start 混合形态，复用 startmenu 子模块。
- **animation.c [扩展]**：新增 Launcher/Dock/Snap 动画类型 + reduced 模式。
- **control.c [扩展]**：补齐 TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 实现。
- **event_queue.c [扩展]**：新增 PRIO_LAUNCHER + Command Key Mapping。
- **legacy_compat.h/c [新增]**：旧 gui.h API 委托至 Control System。
- **应用层 [改造]**：filemgr/editor/terminal/devstudio/taskmgr/settings 使用统一控件 + Theme 令牌。
- **platform/ [新增目录]**：Path API + Platform API + Permission API + 4 宿主桥接实现。
- **installer.c [扩展] + updater/uninstaller [新增]**：完整安装/更新/卸载状态机。

**配置项及取值策略**
- 所有度量通过 `theme_get_metric` 获取，按 `gfx_height()>=900` 分高低分辨率档。
- 模糊分级：裸机默认 BLUR_LEVEL_1（半透明纯色），LFB 且性能允许时 BLUR_LEVEL_2/3（轻/强模糊）。
- 半透明 alpha 值：Dock/顶栏/标题栏 LFB 模式取 220，8bpp 降级为实色。
- 动画时长：默认 150ms（Hover）/ 200ms（Window/Launcher），reduced 模式缩半。
- Glyph Cache 容量：8bpp ≤ 512KB / LFB ≤ 2MB。
- Surface Cache 容量：LFB ≤ 4MB，8bpp 不启用（节省内存）。

### 2.1.3 实现设计文档

#### 模糊分级状态机

```plantuml
@startuml
title 模糊分级降级状态机

state "Level 3 (强模糊)" as L3
state "Level 2 (轻模糊)" as L2
state "Level 1 (半透明纯色)" as L1
state "Level 0 (纯色)" as L0

[*] --> L1 : 裸机默认

L1 --> L2 : LFB 且性能允许\n(用户配置或自动检测)
L2 --> L3 : 性能充裕\n(高分辨率 + 帧率达标)
L3 --> L2 : 帧率下降\n(自动降级)
L2 --> L1 : 帧率持续下降\n(自动降级)
L1 --> L0 : 8bpp 模式\n(无 alpha 能力)

note right of L1 : 裸机默认\n保证帧率与稳定性
note right of L3 : 仅 LFB 且性能允许\nblur_radius=8
@enduml
```

**触发条件与处理策略**
- 裸机启动：默认 L1，`theme_get_blur_radius` 返回 0（半透明纯色叠加）。
- LFB 启动：默认 L2，`theme_get_blur_radius` 返回 4。
- 帧率监测：`compositor` 每秒统计帧率，<25 FPS 时自动降级一级，>40 FPS 持续 5 秒时升级一级（滞后避免抖动）。
- 用户配置：Settings 提供手动切换，覆盖自动检测。

#### Window Snap 流程

```plantuml
@startuml
title Window Snap 触发与提交流程

start
:用户拖动窗口标题栏;
:wm 主循环检测拖动状态;
:win_snap_on_drag(a, mx, my);
if (鼠标进入边缘触发区?) then (是)
    :判定 Snap 区域\n(左/右/上/四角);
    :win_snap_preview_draw(region)\n绘制半透明预览;
    :compositor_invalidate(预览区);
else (否)
    :清除预览;
endif
if (用户松手?) then (是)
    if (有 Snap 区域?) then (是)
        :win_snap_commit(a, region)\n保存原几何 + 设置新几何;
        :a->snap_region = region;
        :compositor_invalidate_all;
    else (否)
        :正常拖动结束;
    endif
endif
stop
@enduml
```

**触发条件与处理策略**
- 边缘触发区：左/右边缘 8px 触发半屏；顶部 8px 触发最大化；四角 16px 触发四分之一屏。
- 预览：半透明 accent 色填充预览矩形，alpha=120，每帧重绘预览区。
- 提交：保存原几何至 `a->ox/oy/ow/oh`，设置新几何，`a->snap_region = region`。
- 还原：拖动 Snap 状态窗口标题栏时先还原原几何再跟随鼠标（与最大化拖动还原一致）。
- `wm_constrain` 在 `a->snap_region != none` 时跳过边界钳制（Snap 几何已合法）。

#### Launcher 模式切换状态机

```plantuml
@startuml
title Launcher 模式切换状态机

state "关闭" as Closed
state "Spotlight 搜索" as Spotlight
state "Launchpad 网格" as Launchpad
state "Start 菜单" as Start

[*] --> Closed

Closed --> Spotlight : 搜索快捷键\n(Cmd+Space / Ctrl+Space)
Closed --> Launchpad : Launchpad 快捷键/手势\n(F4 / 上滑)
Closed --> Start : Dock/顶栏入口点击

Spotlight --> Closed : Esc / 点击外部 / 启动结果
Launchpad --> Closed : Esc / 点击外部 / 启动应用
Start --> Closed : Esc / 点击外部 / 启动应用

Spotlight --> Launchpad : 模式切换键\n(可选)
Launchpad --> Spotlight : 模式切换键\n(可选)

note right of Spotlight : 实时搜索过滤\n键盘导航
note right of Launchpad : 全屏应用网格\n翻页/滚动
note right of Start : 复用 startmenu\n+搜索+固定+最近+用户+电源
@enduml
```

**触发条件与处理策略**
- Spotlight：`launcher_open(LAUNCHER_SPOTLIGHT)`，绘制搜索框 + 实时过滤结果列表，键盘上下/Enter/Esc。
- Launchpad：`launcher_open(LAUNCHER_LAUNCHPAD)`，全屏应用网格，单击启动。
- Start：`launcher_open(LAUNCHER_START)`，复用 `startmenu` 子模块 + 搜索区 + 固定/最近/用户/电源区。
- 展开/收起动画：`anim_create(ANIM_LAUNCHER_OPEN/CLOSE, 200)`，缩放 + 淡入。
- 点击外部收起：`launcher_on_click` 检测点击不在 Launcher 矩形时收起。

#### 更新器状态机

```plantuml
@startuml
title 更新器状态机

state "check (版本检查)" as Check
state "download (下载)" as Download
state "verify (校验)" as Verify
state "backup (备份)" as Backup
state "install (安装)" as Install
state "verify_install (验证安装)" as VerifyInst
state "done (完成)" as Done
state "failed (失败)" as Failed
state "rollback (回滚)" as Rollback

[*] --> Check

Check --> Download : 有新版本
Check --> Done : 已是最新
Download --> Verify : 下载完成
Download --> Failed : 下载失败\n(支持续传/重试)
Verify --> Backup : 校验通过
Verify --> Failed : 校验失败\n(删除已下载包)
Backup --> Install : 备份完成
Install --> VerifyInst : 安装完成
Install --> Rollback : 安装失败
VerifyInst --> Done : 验证通过
VerifyInst --> Rollback : 验证失败
Rollback --> Done : 回滚成功\n(恢复备份版本)
Rollback --> Failed : 回滚失败\n(提示手动恢复)

Failed --> [*] : 提示用户
Done --> [*] : 提示重启
@enduml
```

**触发条件与处理策略**
- 每步失败可回滚至备份版本；回滚失败时提示严重错误 + 引导手动恢复（使用安装介质）。
- 进度反馈：下载/安装/卸载显示进度条 + 取消按钮。
- 权限提升：进入 install 阶段前经 `permission_request` 显式请求。

## 2.2 接口设计

### 2.2.1 总体设计

本需求以**新增模块 + 既有模块扩展**为主，保证 `app_t` 回调契约、`HT_*` 命中语义、`taskbar_*`/`desktop_*`/`wm_*` 函数签名不变。新增模块经新头文件暴露接口；既有模块经枚举追加（向后兼容）与函数体内实现扩展。

| 接口分类 | 接口 | 变更类型 | 稳定性 |
|---------|------|---------|--------|
| 主题 | `theme_get_blur_level()` / `theme_set_blur_level(blur_level_t)` | 新增 | 稳定 |
| 主题 | `blur_level_t` 枚举 | 新增 | 稳定 |
| 主题 | `light_colors_lfb[]` / `light_colors_8bpp[]` 浅色色板 | 新增内部 | 稳定 |
| 主题 | `anim_token_t` 追加 LAUNCHER/DOCK/SNAP 项 | 枚举追加 | 稳定 |
| 字体 | `font_measure_text(const char* s)` | 新增 | 稳定 |
| 字体 | `font_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg)` | 新增 | 稳定 |
| 字体 | `glyph_cache_get/put/clear(...)` | 新增 | 稳定 |
| 窗口 | `app_t.snap_region` 字段 | 结构体追加（向后兼容） | 稳定 |
| Snap | `win_snap_on_drag(app_t*, int mx, int my)` | 新增 | 稳定 |
| Snap | `win_snap_preview_draw(int region)` | 新增 | 稳定 |
| Snap | `win_snap_commit(app_t*, int region)` | 新增 | 稳定 |
| Snap | `snap_region_t` 枚举 | 新增 | 稳定 |
| Launcher | `launcher_open(launcher_mode_t)` / `launcher_close()` | 新增 | 稳定 |
| Launcher | `launcher_draw(int mx, int my)` | 新增 | 稳定 |
| Launcher | `launcher_on_key(int key)` / `launcher_on_click(int mx, int my)` | 新增 | 稳定 |
| Launcher | `launcher_mode_t` 枚举 | 新增 | 稳定 |
| 动画 | `anim_set_reduced(int)` / `anim_get_reduced()` | 新增 | 稳定 |
| 动画 | `anim_type_t` 追加 LAUNCHER/DOCK/SNAP 项 | 枚举追加 | 稳定 |
| 控件 | `control_draw/on_mouse/on_key` 补齐 TextArea/TreeView/Menu/Dialog 分支 | 实现补齐 | 稳定 |
| 事件 | `event_priority_t` 追加 `PRIO_LAUNCHER` | 枚举追加 | 稳定 |
| 事件 | `event_map_command_key(int key)` | 新增 | 稳定 |
| 合成 | `surface_cache_get/put/invalidate(...)` | 新增 | 稳定 |
| 兼容 | `legacy_compat_init()` + 旧 gui.h 委托 | 新增 | 稳定 |
| 平台 | `path_join/normalize/get_home/get_temp/get_separator/is_absolute(...)` | 新增 | 稳定 |
| 平台 | `platform_open_file/save_file/launch_process/clipboard_get/set/notify/get_env(...)` | 新增 | 稳定 |
| 平台 | `permission_request/check(...)` | 新增 | 稳定 |
| 平台 | `host_platform_t` 枚举 + `host_get_platform()` | 新增 | 稳定 |
| 更新 | `updater_check_version/download/verify/backup/install/rollback(...)` | 新增 | 稳定 |
| 更新 | `update_stage_t` 枚举 | 新增 | 稳定 |
| 卸载 | `uninstaller_run/complete(...)` | 新增 | 稳定 |
| 应用 | filemgr/editor/terminal/devstudio/taskmgr/settings 改造 | 实现改造 | 稳定 |

**接口变更策略**
- 零签名变更：既有公开接口签名不变，仅函数体内实现扩展。
- 枚举追加：所有新增枚举项追加在末尾，既有值不变（向后兼容）。
- 结构体追加字段：`app_t.snap_region` 默认 `SNAP_NONE`，既有应用不修改即可运行。
- 新增模块：经新头文件暴露接口，不污染既有头文件。

### 2.2.2 接口清单

#### 主题接口组（theme.c / theme_api.h）

**`blur_level_t theme_get_blur_level(void)`**
- 业务说明：返回当前模糊分级（0..3）。
- 前置条件：`theme_init` 已调用。
- 后置条件：返回值 ∈ {BLUR_LEVEL_0, BLUR_LEVEL_1, BLUR_LEVEL_2, BLUR_LEVEL_3}。
- 调用示例：`blur_level_t bl = theme_get_blur_level();`

**`void theme_set_blur_level(blur_level_t level)`**
- 业务说明：设置模糊分级，切换后 `compositor_invalidate_all` 全屏重绘。
- 前置条件：`theme_init` 已调用。
- 后置条件：`theme_get_blur_level()` 返回新值；`theme_get_blur_radius()` 按新值返回。
- 调用示例：`theme_set_blur_level(BLUR_LEVEL_2);`

#### 字体接口组（font.h/c + glyph_cache.h/c）

**`int font_measure_text(const char* s)`**
- 业务说明：测量文本像素宽度，委托 `cjk_text_w`，结果可被 Glyph Cache 加速。
- 前置条件：`s` 非空。
- 后置条件：返回宽度（ASCII 8px / 汉字 16px × g_sf）。
- 调用示例：`int w = font_measure_text("FSOS 桌面");`

**`void font_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg)`**
- 业务说明：绘制文本，委托 `cjk_ui_text`，经 Glyph Cache 加速。
- 前置条件：`s` 非空。
- 后置条件：文本已绘制；字形已存入 Glyph Cache。
- 调用示例：`font_draw_text(10, 10, "FSOS 桌面", COLOR_FG, COLOR_BG);`

**`const uint8_t* glyph_cache_get(uint32_t cp, int size, uint8_t fg)`**
- 业务说明：查询字形位图缓存。
- 前置条件：无。
- 后置条件：返回位图指针（NULL 表示未命中）。
- 调用示例：`const uint8_t* g = glyph_cache_get(0x4e2d, 16, COLOR_FG);`

#### Window Snap 接口组（win_snap.h/c）

**`snap_region_t win_snap_on_drag(app_t* a, int mx, int my)`**
- 业务说明：拖动中检测 Snap 触发区域。
- 前置条件：`a` 非空，处于拖动状态。
- 后置条件：返回触发的 Snap 区域（none/left_half/right_half/top_half/quarter_*）。
- 调用示例：`snap_region_t r = win_snap_on_drag(a, mx, my); if (r != SNAP_NONE) win_snap_preview_draw(r);`

**`void win_snap_preview_draw(int region)`**
- 业务说明：绘制半透明 Snap 预览矩形。
- 前置条件：`region != SNAP_NONE`。
- 后置条件：预览区已绘制；`compositor_invalidate` 预览区。
- 调用示例：`win_snap_preview_draw(SNAP_LEFT_HALF);`

**`void win_snap_commit(app_t* a, int region)`**
- 业务说明：提交 Snap，保存原几何并设置新几何。
- 前置条件：`a` 非空，`region != SNAP_NONE`。
- 后置条件：`a->ox/oy/ow/oh` 保存原几何；`a->x/y/w/h` 设置 Snap 几何；`a->snap_region = region`。
- 调用示例：`win_snap_commit(a, SNAP_LEFT_HALF);`

#### Launcher 接口组（launcher.h/c）

**`void launcher_open(launcher_mode_t mode)`**
- 业务说明：展开 Launcher 至指定模式。
- 前置条件：`theme_init` 已调用。
- 后置条件：Launcher 展开；`anim_create(ANIM_LAUNCHER_OPEN, 200)` 启动展开动画。
- 调用示例：`launcher_open(LAUNCHER_SPOTLIGHT);`

**`void launcher_draw(int mx, int my)`**
- 业务说明：绘制 Launcher 面板（按当前模式）。
- 前置条件：Launcher 已展开。
- 后置条件：面板已绘制；`compositor_invalidate` 面板区。
- 调用示例：`if (launcher_is_open()) launcher_draw(mx, my);`

**`int launcher_on_key(int key)`**
- 业务说明：处理键盘事件（方向键/Enter/Esc/Tab/字符输入）。
- 前置条件：Launcher 已展开。
- 后置条件：返回 1=消费；Esc 时收起 Launcher。
- 调用示例：`if (launcher_is_open() && launcher_on_key(key)) return;`

**`int launcher_on_click(int mx, int my)`**
- 业务说明：处理鼠标点击，点击外部收起。
- 前置条件：Launcher 已展开。
- 后置条件：返回 1=消费；点击外部时收起。
- 调用示例：`if (launcher_is_open() && launcher_on_click(mx, my)) return;`

#### 动画接口组（animation.c / animation.h）

**`void anim_set_reduced(int reduced)`**
- 业务说明：设置降低动画模式，reduced=1 时所有动画时长缩半。
- 前置条件：无。
- 后置条件：`anim_get_reduced()` 返回新值；后续 `anim_create` 时长按 reduced 缩半。
- 调用示例：`anim_set_reduced(1);`

#### 平台抽象层接口组（platform/）

**`int path_join(char* dst, int dst_size, const char* a, const char* b)`**
- 业务说明：拼接路径，按宿主选择分隔符。
- 前置条件：`dst` 至少 `dst_size` 字节。
- 后置条件：返回 0=成功，-1=缓冲不足。
- 调用示例：`char p[256]; path_join(p, sizeof(p), path_get_home(), ".fsos");`

**`const char* path_get_separator(void)`**
- 业务说明：返回当前平台路径分隔符（Win `\` / 其他 `/`）。
- 调用示例：`const char* sep = path_get_separator();`

**`int platform_open_file(const char* path)`**
- 业务说明：跨平台打开文件（宿主原生文件对话框或内核直接打开）。
- 前置条件：`path` 非空。
- 后置条件：返回文件句柄或错误码。
- 调用示例：`int fd = platform_open_file("/etc/fstab");`

**`int permission_request(permission_type_t type)`**
- 业务说明：请求权限提升（Win UAC / macOS Sandbox / Linux sudo / FSOS 直接授予）。
- 前置条件：无。
- 后置条件：返回 1=授予，0=拒绝。
- 调用示例：`if (permission_request(PERM_INSTALL)) { updater_install(...); }`

#### 更新器接口组（updater.h/c）

**`int updater_check_version(const char* current, const char** latest)`**
- 业务说明：检查最新版本。
- 前置条件：`current` 非空。
- 后置条件：返回 1=有新版本，0=已是最新，-1=检查失败；`*latest` 填充最新版本号。
- 调用示例：`const char* latest; if (updater_check_version("1.0.0", &latest)) { /* 提示更新 */ }`

**`int updater_run(const char* download_url, const char* signature)`**
- 业务说明：执行完整更新流程（download → verify → backup → install → verify_install），失败回滚。
- 前置条件：`permission_request(PERM_INSTALL)` 已授予。
- 后置条件：返回 0=成功，-1=失败已回滚，-2=回滚失败。
- 调用示例：`int r = updater_run(url, sig);`

#### 卸载器接口组（uninstaller.h/c）

**`int uninstaller_run(int complete)`**
- 业务说明：执行卸载，complete=1 时清理所有（含用户配置），complete=0 时保留用户文档/配置。
- 前置条件：`permission_request(PERM_UNINSTALL)` 已授予。
- 后置条件：返回 0=成功，-1=失败。
- 调用示例：`if (permission_request(PERM_UNINSTALL)) uninstaller_run(0);`

## 2.3 数据模型

### 2.3.1 设计目标

**需支持的业务场景**
- 17 Phase 全覆盖：Theme/Font/WM/Snap/Compositor/Shell/Dock/Launcher/Animation/Control/应用改造/PAL/Host Compat/Installer。
- 跨显示模式（8bpp / LFB / UEFI GOP）与跨宿主平台（FSOS / Win / macOS / Linux）一致体验。
- 模糊分级 4 级 + 降级策略。
- Snap 7 区域 + 预览。
- Launcher 3 模式 + 实时搜索。
- 更新器 9 阶段状态机 + 回滚。

**性能、容量、扩展性目标**
- GUI 总内存：8bpp ≤ 2MB / LFB ≤ 8MB（含双缓冲 + 窗口 + 主题 + 控件池 + 动画 + 缓存）。
- Glyph Cache：8bpp ≤ 512KB / LFB ≤ 2MB。
- Surface Cache：LFB ≤ 4MB，8bpp 不启用。
- 动画池：16→24（评估 Launcher/Dock/Snap 同时活跃）。
- 事件队列：64 不变。
- 窗口上限：NAPP=10 不变。

**与存量数据的兼容策略**
- `app_t` 结构体仅追加 `snap_region` 字段（默认 SNAP_NONE），既有应用不修改即可运行。
- `g_app[NAPP]` / `g_icons[]` / `g_nicon` 不变。
- 所有枚举追加项追加在末尾，既有值不变（向后兼容）。
- 旧 GUI API（gui.h）经 Legacy Compat Layer 委托至新 Control System，旧应用不修改即可运行。

### 2.3.2 模型实现

```plantuml
@startuml
title GUI 子系统核心数据模型

class blur_level_t <<enum>> {
  + BLUR_LEVEL_0
  + BLUR_LEVEL_1
  + BLUR_LEVEL_2
  + BLUR_LEVEL_3
}

class snap_region_t <<enum>> {
  + SNAP_NONE
  + SNAP_LEFT_HALF
  + SNAP_RIGHT_HALF
  + SNAP_TOP_HALF
  + SNAP_QUARTER_TL
  + SNAP_QUARTER_TR
  + SNAP_QUARTER_BL
  + SNAP_QUARTER_BR
}

class launcher_mode_t <<enum>> {
  + LAUNCHER_SPOTLIGHT
  + LAUNCHER_LAUNCHPAD
  + LAUNCHER_START
}

class update_stage_t <<enum>> {
  + STAGE_CHECK
  + STAGE_DOWNLOAD
  + STAGE_VERIFY
  + STAGE_BACKUP
  + STAGE_INSTALL
  + STAGE_VERIFY_INSTALL
  + STAGE_ROLLBACK
  + STAGE_DONE
  + STAGE_FAILED
}

class host_platform_t <<enum>> {
  + HOST_FSOS
  + HOST_WINDOWS
  + HOST_MACOS
  + HOST_LINUX
}

class app_t {
  + name : const char*
  + x, y, w, h : int
  + open, minimized, maximized : int
  + ox, oy, ow, oh : int
  + z : int
  + snap_region : snap_region_t
  + draw : void(*)(int,int,int,int)
  + on_key : int(*)(int)
  + on_mouse : int(*)(int,int,int)
  + on_tick : int(*)(void)
  + on_rmouse : int(*)(int,int)
}

class metric_token_t <<enum>> {
  + METRIC_TITLE_HEIGHT
  + METRIC_TASKBAR_HEIGHT
  + ... (既有 17 项)
}

class anim_type_t <<enum>> {
  + ANIM_WINDOW_OPEN
  + ... (既有 8 项)
  + ANIM_LAUNCHER_OPEN
  + ANIM_LAUNCHER_CLOSE
  + ANIM_DOCK_MAGNIFY
  + ANIM_SNAP_PREVIEW
}

class glyph_cache_entry_t {
  + codepoint : uint32_t
  + size : int
  + fg : uint8_t
  + bitmap : uint8_t*
  + hit_count : int
  + next : glyph_cache_entry_t*
}

class surface_cache_entry_t {
  + id : int
  + geom_hash : uint32_t
  + bitmap : uint8_t*
  + size : int
  + hit_count : int
}

class update_task_t {
  + current_version : const char*
  + target_version : const char*
  + download_url : const char*
  + signature : const char*
  + backup_path : char*
  + stage : update_stage_t
  + progress : int
}

class launcher_entry_t {
  + kind : launcher_entry_kind_t
  + name : const char*
  + target : const char*
  + relevance : int
}

note "app_t 仅追加 snap_region 字段\n枚举追加项均在末尾\n向后兼容" as N1

app_t .. N1
metric_token_t .. N1
anim_type_t .. N1

@enduml
```

**对象关系说明**
- `app_t`（结构体）：唯一扩展点是新增 `snap_region` 字段（默认 SNAP_NONE），既有应用不修改即可运行。`g_app[NAPP]` 数组定义于 wm.c。
- `blur_level_t` / `snap_region_t` / `launcher_mode_t` / `update_stage_t` / `host_platform_t`（枚举）：新增枚举，由对应模块查询/设置。
- `metric_token_t` / `anim_type_t`（枚举）：追加新项在末尾，既有值不变（向后兼容）。
- `glyph_cache_entry_t`（结构体）：Glyph Cache 哈希表条目，键 = (codepoint, size, fg)，LRU 淘汰。
- `surface_cache_entry_t`（结构体）：Surface Cache 条目，键 = (id, geom_hash)，窗口移动/缩放/内容变化时失效。
- `update_task_t`（结构体）：更新任务状态，按 `update_stage_t` 状态机流转。
- `launcher_entry_t`（结构体）：Launcher 条目（app/file/command），按 relevance 排序。

**对象创建和销毁策略**
- `app_t`：wm.c 静态数组 `g_app[NAPP]`，无动态分配。
- `glyph_cache_entry_t`：Glyph Cache 池预分配，LRU 淘汰复用条目。
- `surface_cache_entry_t`：Surface Cache 池预分配，窗口销毁时失效。
- `update_task_t`：更新器单例，栈上分配。

**持久化策略**
- 主题模式 / 模糊分级 / 动画开关 / 视图偏好：经 Settings 写入配置文件（`~/.fsos/settings.conf`），启动时读取。
- 最近文件记录：`startmenu_record_file` 已有持久化机制，复用。
- 更新备份：`backup_path` 目录，更新前写入，更新成功后可选清理。
---

# 三、17 Phase 技术实现方案

> **阶段优先级分层**
> - **基础设施层（Phase 1-5）**：架构分析 / Theme / Font / WM / Compositor — 必须先完成，为上层提供稳定基座。
> - **桌面外壳层（Phase 6-9）**：Shell / Dock / Launcher / Animation — 依赖基础设施。
> - **控件与应用层（Phase 10-14）**：Control / FileMgr / Editor / Terminal / DevStudio — 依赖桌面外壳。
> - **跨平台与交付层（Phase 15-17）**：PAL / Host Compat / Installer — 依赖应用层完成。
>
> **执行顺序**：严格按 Phase 1→17 顺序推进，每完成一个阶段：编译→测试→检查回归→再进入下一阶段。第一次重点完成 Phase 1（架构分析）与 Phase 2（Theme Foundation），再据实际情况进入 Phase 3（Font）或 Phase 4（Window Manager）。

## 3.1 Phase 1：架构分析

**目标**：盘点当前 GUI 架构现状，明确已交付能力与缺口，产出 17 Phase 映射表。

**前置依赖**：无。

**技术方案**：
1. 扫描 `first/user/` 全部 64 个 C/H 文件，按模块归类（Theme/Font/WM/Compositor/Shell/Dock/Launcher/Animation/Control/Input/Apps/PAL/Installer）。
2. 对照本设计文档 §1.1 已实现功能表，标注每模块的匹配度（100%/75%/50%/25%）。
3. 产出 `architecture_analysis.md`：已交付模块清单 + 缺口模块清单 + 17 Phase 映射表 + 每 Phase 前置依赖与可验证产出。
4. 标注既有成果与 macOS 主方向的冲突点（如 Taskbar 已改造为 Dock，无冲突；Start Menu 需扩展为 Launcher 混合形态）。

**改动文件**：无（仅产出分析文档，不修改代码）。

**验收点**：架构现状分析文档就绪；17 Phase 映射表就绪；构建状态不变。

## 3.2 Phase 2：Theme + Design Tokens（FSOS Design System）

**目标**：扩展 Theme API 至完整设计令牌体系，新增模糊分级 4 级 + 浅色主题 + FSOS Identity 令牌。

**前置依赖**：Phase 1。

**技术方案**：
1. **theme_api.h 扩展**：
   - 新增 `blur_level_t` 枚举（BLUR_LEVEL_0/1/2/3）。
   - 新增 `theme_get_blur_level` / `theme_set_blur_level` 声明。
   - `token_category_t` 追加 `TOKEN_CATEGORY_BLUR_LEVEL`。
   - `color_token_t` 追加 FSOS Identity 令牌（COLOR_FSOS_ACCENT / COLOR_FSOS_LOGO 等，可选）。
2. **theme.c 扩展**：
   - 新增 `light_colors_lfb[]` / `light_colors_8bpp[]` 浅色主题色板（21 项）。
   - `theme_get_color` 按 `g_mode` 分支选择深/浅色板。
   - 新增 `g_blur_level` 全局变量，`theme_init` 时按宿主与显示模式设置默认值（裸机 BLUR_LEVEL_1 / LFB BLUR_LEVEL_2）。
   - `theme_get_blur_radius` 改为按 `g_blur_level` 返回（0/0/4/8）。
   - 新增 `theme_get_blur_level` / `theme_set_blur_level` 实现，`theme_set_blur_level` 调用 `compositor_invalidate_all`。
3. **FSOS Identity 保留**：在深色主题色板中保留 FSOS 标志色（蓝色强调 #4a9eff 基准 + 独立配色微调），不复制 macOS/Windows 11 具体色值。
4. **明度层级单调**：校验 `dark_colors_lfb[]` 满足 壁纸 < 面板 < 标题栏 < 聚焦 单调递增（复用 modern_ui LUM_* 规范）。

**改动文件**：theme_api.h / theme.c。

**验收点**：`theme_get_blur_level` 返回正确分级；浅色主题切换后视觉正确；裸机默认 BLUR_LEVEL_1；明度层级单调；既有单测全绿。

## 3.3 Phase 3：Font / Text 基础设施

**目标**：提供统一字体接口 + Glyph Cache，确保中英混排正确与高性能。

**前置依赖**：Phase 2。

**技术方案**：
1. **新增 font.h / font.c**：
   - `font_measure_text(const char* s)` 委托 `cjk_text_w`，结果可被 Glyph Cache 加速。
   - `font_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg)` 委托 `cjk_ui_text`，绘制前查询 Glyph Cache，命中则直接 blit，未命中则绘制后存入。
   - `font_draw_text_over`（透明背景版）委托 `cjk_ui_text_over`。
   - `font_text_ellipsis` / `font_text_ellipsis_over` 委托 `cjk_ui_text_ellipsis*`。
2. **新增 glyph_cache.h / glyph_cache.c**：
   - 哈希表（键 = `(codepoint << 16) | (size << 8) | fg`）+ LRU 链表。
   - 池预分配 `GLYPH_CACHE_CAPACITY` 条目（8bpp 256 / LFB 1024），容量按内存预算限定（8bpp ≤ 512KB / LFB ≤ 2MB）。
   - `glyph_cache_get(cp, size, fg)` 返回位图指针或 NULL。
   - `glyph_cache_put(cp, size, fg, bitmap)` 存入（LRU 淘汰最旧）。
   - `glyph_cache_clear()` 清空（主题切换/模式切换时调用）。
3. **基础设施修复**：若 `cjk_*` 存在宽度计算/混排缺陷，优先修复 cjk.c 而非绕过。
4. **字形缺失处理**：未内嵌 Unicode 字符以占位符 □ 替代，不乱码崩溃。
5. **超长文本截断**：`font_text_ellipsis` 按测量宽度截断 + 追加 "…"。

**改动文件**：新增 font.h / font.c / glyph_cache.h / glyph_cache.c；可能修复 cjk.c。

**验收点**：中英混排正确显示无乱码；宽度计算准确；Glyph Cache 命中率 >90%（重复绘制同一字形）；超长文本截断显示 "…"；既有单测全绿。

## 3.4 Phase 4：Window Manager

**目标**：扩展窗口管理器，新增 Window Snap + 窗口状态机完善 + 应用回调异常隔离。

**前置依赖**：Phase 2（Theme blur_level）。

**技术方案**：
1. **app_t 扩展**：window.h 中 `app_t` 新增 `snap_region` 字段（默认 `SNAP_NONE`），向后兼容。
2. **新增 snap_region_t 枚举**：SNAP_NONE / SNAP_LEFT_HALF / SNAP_RIGHT_HALF / SNAP_TOP_HALF / SNAP_QUARTER_TL / SNAP_QUARTER_TR / SNAP_QUARTER_BL / SNAP_QUARTER_BR。
3. **新增 win_snap.h / win_snap.c**：
   - `win_snap_on_drag(app_t* a, int mx, int my)`：检测鼠标进入边缘触发区（左/右 8px → 半屏；顶部 8px → 最大化；四角 16px → 四分之一屏），返回 snap_region_t。
   - `win_snap_preview_draw(int region)`：按区域计算预览几何 + 半透明 accent 色填充（alpha=120）+ `compositor_invalidate` 预览区。
   - `win_snap_commit(app_t* a, int region)`：保存原几何至 `a->ox/oy/ow/oh`，按 region 设置新几何，`a->snap_region = region`，`compositor_invalidate_all`。
   - `win_snap_restore(app_t* a)`：还原原几何，`a->snap_region = SNAP_NONE`。
4. **wm.c 主循环扩展**：
   - 拖动处理段插入 `win_snap_on_drag` 调用，触发时绘制预览。
   - 松手时若有 Snap 区域则 `win_snap_commit`，否则正常拖动结束。
   - Snap 状态窗口拖动标题栏时先 `win_snap_restore` 再跟随鼠标（与最大化拖动还原一致）。
5. **wm_constrain 扩展**：`a->snap_region != SNAP_NONE` 时跳过边界钳制（Snap 几何已合法）。
6. **应用回调异常隔离**：wm.c 主循环包裹 `a->draw` / `a->on_key` / `a->on_mouse` / `a->on_tick` / `a->on_rmouse` 调用，异常时标记 `a->open=0` 并关闭窗口，不影响其他窗口与桌面（复用 safe_callback.h 机制）。
7. **窗口数量上限**：超过 NAPP=10 时拒绝创建新窗口，提示用户关闭已有窗口。
8. **轻量透明/模糊**：LFB 且 `theme_get_blur_level() >= BLUR_LEVEL_2` 时，窗口标题栏经 `compositor_snapshot_backdrop` + 模糊 + 半透明叠加；性能不足或 8bpp 降级为纯色。

**改动文件**：window.h / window.c / wm.c；新增 win_snap.h / win_snap.c。

**验收点**：Snap 拖动至左/右/上/四角触发预览 + 松手贴靠；Snap 状态拖动还原；应用回调异常隔离；窗口数量上限提示；既有单测全绿。

## 3.5 Phase 5：Compositor / Dirty Region

**目标**：扩展合成器，集成 Surface Cache + 动画脏区域合并 + 帧率监测驱动模糊分级自动降级。

**前置依赖**：Phase 2（blur_level）/ Phase 4（Snap 预览脏区）。

**技术方案**：
1. **新增 surface_cache.h / surface_cache.c**：
   - 哈希表（键 = `(id << 16) | geom_hash`）+ LRU 链表。
   - 池预分配 `SURFACE_CACHE_CAPACITY` 条目（LFB 16 / 8bpp 0 不启用），容量 ≤ 4MB。
   - `surface_cache_get(id, geom)` 返回位图或 NULL。
   - `surface_cache_put(id, geom, bitmap, size)` 存入。
   - `surface_cache_invalidate(id)` 窗口移动/缩放/内容变化时调用。
2. **compositor.c 扩展**：
   - 合成静态窗口前查询 Surface Cache，命中则直接 blit，未命中则合成后存入。
   - 动画推进产生的脏区域经 `compositor_invalidate` 合并入帧脏集合。
   - 动画结束时该区域不再标记脏（`anim_tick` 返回 0 时跳过）。
3. **帧率监测**：
   - compositor.c 新增 `g_frame_count` / `g_fps_sample_start`，每秒统计帧率。
   - 帧率 <25 FPS 持续 2 秒时自动 `theme_set_blur_level(current - 1)` 降级。
   - 帧率 >40 FPS 持续 5 秒时自动 `theme_set_blur_level(current + 1)` 升级（滞后避免抖动）。
4. **脏区域过大退化**：脏区域集合覆盖超过屏幕 70% 时退化为全屏重绘（`compositor_invalidate_all`）。
5. **双缓冲**：所有合成经后台缓冲，`compositor_flip` 单次翻页，禁止直接写前台缓冲。

**改动文件**：compositor.c / compositor.h；新增 surface_cache.h / surface_cache.c。

**验收点**：局部重绘仅重绘脏区；Surface Cache 命中静态窗口；动画结束停止标记脏；帧率监测驱动模糊分级自动降级；无闪烁撕裂；既有单测全绿。

## 3.6 Phase 6：Desktop Shell

**目标**：复用 gui_macos_style 已交付的顶栏/图标/壁纸/右键菜单，扩展状态指示与右键菜单统一控件。

**前置依赖**：Phase 2 / Phase 5。

**技术方案**：
1. **复用既有成果**：`desktop_draw_wallpaper` / `desktop_draw_topbar` / `desktop_topbar_h` / `desktop_icon_rect` / `desktop_draw_icons` / `desktop_draw_context_menu` 已被 gui_macos_style 实现激活，本期直接复用。
2. **顶栏状态指示扩展**：`desktop_draw_topbar` 右侧扩展网络/音量/电池状态指示（从右向左排列），低分辨率（<480px）时仅显示时钟。
3. **右键菜单统一控件**：`desktop_draw_context_menu` 改用 control.h 的 `CTRL_CONTEXTMENU` 控件，视觉与其他右键菜单一致。
4. **刷新桌面**：`desktop_ctx_execute` 的"刷新桌面"项调用 `compositor_invalidate_all` 全屏重绘。
5. **选中与启动分离**：首次单击选中图标（`g_icons[i].selected=1`），再次双击启动；点击桌面空白处清除所有选中。
6. **图标避让顶栏**：`desktop_icon_rect` 起始 Y 坐标 > `desktop_topbar_h()`（gui_macos_style 已实现）。
7. **壁纸加载失败回退**：壁纸资源缺失时回退至纯色背景（`theme_get_color(COLOR_BG)`）。

**改动文件**：shell.c（顶栏状态指示扩展 + 右键菜单统一控件）。

**验收点**：顶栏贴顶全宽半透明 + 左侧 FSOS/菜单名 + 右侧时钟/状态；图标右侧起排网格；右键菜单统一风格；刷新桌面全屏重绘；既有单测全绿。

## 3.7 Phase 7：Dock / Taskbar Hybrid

**目标**：复用 gui_macos_style 已交付的 Dock，扩展相邻图标连带放大与配置化固定应用。

**前置依赖**：Phase 2 / Phase 5 / Phase 6。

**技术方案**：
1. **复用既有成果**：`taskbar_draw` / `taskbar_hit_action` / `taskbar_get_rect` 已被 gui_macos_style 改造为 Dock（居中悬浮 + 放大 + 阴影 + 运行指示圆点），本期直接复用。
2. **相邻图标连带放大**：`taskbar_draw` 放大效果扩展，按距离悬停图标的索引差衰减放大倍数（`magnify = base × (1 + (factor-1) × decay^|i-hover|)`，decay=0.5）。
3. **配置化固定应用**：固定应用列表从硬编码 `pinned[]={6,5,8,4,3}` 改为读取配置文件（`~/.fsos/dock.conf`），缺失时回退默认列表。
4. **Dock 点击行为**：单击未打开应用启动；已打开未聚焦聚焦；已打开已聚焦最小化（macOS 行为）。
5. **超屏宽自动缩小**：图标总数超屏宽 90% 时自动缩小图标尺寸与间距，下限 16px。
6. **8bpp 降级**：Dock 背景降级为深色实色，保留圆角与阴影。

**改动文件**：taskbar.c（连带放大 + 配置化）。

**验收点**：Dock 居中悬浮 + 半透明圆角 + 阴影；悬停图标及相邻放大；运行指示圆点；点击行为正确；超屏宽自动缩小；8bpp 降级；既有单测全绿。

## 3.8 Phase 8：Launcher / Search（Spotlight + Launchpad + Start 混合）

**目标**：新增 Launcher 模块，集成 Spotlight 搜索 + Launchpad 全屏网格 + Start 开始菜单三种形态。

**前置依赖**：Phase 2 / Phase 5 / Phase 9（Animation，可同步推进）。

**技术方案**：
1. **新增 launcher.h / launcher.c**：
   - `launcher_mode_t` 枚举（LAUNCHER_SPOTLIGHT / LAUNCHER_LAUNCHPAD / LAUNCHER_START）。
   - `launcher_open(mode)` / `launcher_close()` / `launcher_is_open()` / `launcher_get_mode()`。
   - `launcher_draw(mx, my)` / `launcher_on_key(key)` / `launcher_on_click(mx, my)` / `launcher_on_mouse_move(mx, my)`。
2. **Spotlight 形态**：
   - 屏幕中央上半部绘制搜索框（圆角半透明 + accent 边框）。
   - 输入实时过滤应用/文件/命令，结果按 relevance 排序，显示前 8 项。
   - 键盘上下选择 / Enter 启动 / Esc 关闭 / Tab 切换类别。
   - 复用 control.h 的 `CTRL_TEXTBOX` + `CTRL_LISTBOX` 控件。
3. **Launchpad 形态**：
   - 全屏半透明背景 + 应用图标网格（按 NAPP 排列，每行 6 列高分辨率 / 4 列低分辨率）。
   - 翻页/滚动（鼠标滚轮 / 方向键）。
   - 单击启动 / Esc 关闭。
4. **Start 形态**：
   - 复用 `startmenu.c` 子模块作为基础，扩展搜索区（顶部 TextBox）+ 固定应用区 + 推荐/最近文件区 + 用户区 + 电源区。
   - 半透明圆角深色背景 + 圆角分区。
5. **展开/收起动画**：`anim_create(ANIM_LAUNCHER_OPEN/CLOSE, 200)`，缩放 + 淡入。
6. **键盘导航**：方向键移动焦点 / Enter 启动 / Esc 收起 / Tab 切换区。
7. **点击外部收起**：`launcher_on_click` 检测点击不在 Launcher 矩形时收起。
8. **电源操作显式**：电源区关机/重启/睡眠显式点击触发，禁止误触。
9. **事件队列集成**：`event_queue_register_handler(PRIO_LAUNCHER, launcher_on_event)`，PRIO_LAUNCHER 介于 CTX_MENU 与 START_MENU 之间。
10. **wm.c 主循环集成**：Launcher 展开时拦截窗口/Dock 事件（Launcher 消费后停止冒泡）。

**改动文件**：新增 launcher.h / launcher.c；event_queue.h / event_queue.c（新增 PRIO_LAUNCHER）；wm.c（主循环集成 Launcher 事件分发）；startmenu.c（复用为子模块，可能微调接口）。

**验收点**：三种模式可唤起；Spotlight 实时过滤 + 键盘导航；Launchpad 全屏网格 + 单击启动；Start 分区完整；展开/收起动画；点击外部收起；电源显式触发；既有单测全绿。

## 3.9 Phase 9：Animation System

**目标**：扩展动画系统，新增 Launcher/Dock/Snap 动画类型 + reduced 模式 + 池容量评估。

**前置依赖**：Phase 2。

**技术方案**：
1. **animation.h 扩展**：
   - `anim_type_t` 追加 `ANIM_LAUNCHER_OPEN` / `ANIM_LAUNCHER_CLOSE` / `ANIM_DOCK_MAGNIFY` / `ANIM_SNAP_PREVIEW`。
   - 新增 `anim_set_reduced(int)` / `anim_get_reduced()` 声明。
   - `ANIM_POOL_SIZE` 从 16 提升至 24（评估 Launcher + Dock 放大 + Snap 预览 + 窗口动画同时活跃）。
2. **animation.c 扩展**：
   - `anim_create` 时长按 `g_reduced` 缩半（reduced=1 时 duration /= 2）。
   - `anim_set_reduced` / `anim_get_reduced` 实现。
   - `anim_tick` 推进所有实例，动画完成时清除标记，该区域不再标记脏。
3. **不耗 CPU**：动画推进合并入脏帧判定，动画结束停止重绘；不引入全屏模糊迭代等耗 CPU 计算。
4. **降级**：8bpp 路径下复杂动画降级为简单动画（淡入淡出/位移），不为视觉牺牲性能。
5. **动画中断**：动画播放中目标元素销毁时 `anim_cancel` 立即终止，清除标记。

**改动文件**：animation.h / animation.c。

**验收点**：Launcher/Dock/Snap 动画播放；reduced 模式时长缩半；动画结束停止标记脏；8bpp 降级简单动画；池容量足够；既有单测全绿。

## 3.10 Phase 10：Control System

**目标**：补齐 TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 控件实现，确保统一视觉与键盘可达。

**前置依赖**：Phase 2 / Phase 3（Font）。

**技术方案**：
1. **control.c 补齐实现**：
   - `CTRL_TEXTAREA`：多行文本编辑，光标移动/选择/复制粘贴，复用 `font_draw_text`。
   - `CTRL_TREEVIEW`：树形列表，展开/折叠，缩进绘制，复用 `depths` 字段。
   - `CTRL_SCROLLBAR`：滚动条，拖动/点击上下箭头/点击轨道。
   - `CTRL_MENU` / `CTRL_CONTEXTMENU`：菜单项列表，悬停高亮，子菜单展开。
   - `CTRL_DIALOG`：模态对话框，标题 + 内容 + 按钮（确定/取消），遮罩背景。
2. **统一视觉**：所有控件按 Theme API 的圆角/间距/字体/颜色令牌绘制，macOS 风格为主。
3. **统一状态机**：NORMAL/HOVER/PRESSED/FOCUSED/DISABLED 五态，各态视觉由 Theme 令牌驱动。
4. **键盘可达**：Tab/Shift+Tab 移动焦点 / Enter/Space 激活 / Esc 取消，复用 `focus_manager_*`。
5. **鼠标交互**：悬停 HOVER / 按下 PRESSED / 点击激活 / 移出 NORMAL。
6. **禁用态**：DISABLED 不响应交互，呈现降低对比的禁用视觉。
7. **legacy_compat.h / legacy_compat.c 新增**：旧 gui.h API（`gui_title_bar` / `gui_button` / `gui_textbox` / `gui_dialog_*`）委托至新 Control System，旧应用不修改即可运行。
8. **gui.c 改造**：`gui_button` / `gui_textbox` / `gui_dialog_*` 改为委托至 control.h。

**改动文件**：control.h / control.c；gui.c（委托）；新增 legacy_compat.h / legacy_compat.c。

**验收点**：所有控件绘制/事件正确；统一视觉 macOS 风格；键盘可达；禁用态不响应；旧 gui.h API 经兼容层正常运行；既有单测全绿。

## 3.11 Phase 11：File Manager（Finder + Explorer 混合）

**目标**：改造文件管理器，采用 Sidebar/Toolbar/Breadcrumb/Content/StatusBar/ContextMenu/Dialog 统一布局。

**前置依赖**：Phase 2 / Phase 3 / Phase 10（Control）。

**技术方案**：
1. **filemgr.c 改造**：
   - **Sidebar**：左侧收藏/位置/设备树，复用 `CTRL_TREEVIEW`。
   - **Toolbar**：顶部后退/前进/上级/新建/删除/视图切换按钮，复用 `CTRL_BUTTON` + `CTRL_ICONBUTTON`。
   - **Breadcrumb**：当前路径面包屑，复用 `CTRL_LABEL` + 分隔符。
   - **Content**：文件网格（`CTRL_LISTBOX` 图标视图）/ 列表（`CTRL_LISTBOX` 详细视图），视图切换记忆偏好。
   - **StatusBar**：底部选中数/容量，复用 `CTRL_LABEL`。
   - **ContextMenu**：右键菜单复用 `CTRL_CONTEXTMENU`。
   - **Dialog**：错误/确认对话框复用 `CTRL_DIALOG`。
2. **统一控件**：所有控件从 control.h 获取，不自行实现。
3. **功能不变**：浏览/打开/新建/删除/改名/磁盘信息业务功能保持不变，仅统一视觉与交互。
4. **右键菜单统一**：文件管理器右键菜单视觉与其他右键菜单一致。
5. **视图切换**：图标/列表视图切换，记忆用户偏好（写入 `~/.fsos/filemgr.conf`）。
6. **文件操作失败**：弹出统一风格错误对话框（`CTRL_DIALOG`）。

**改动文件**：filemgr.c / filemgr.h。

**验收点**：统一布局可见；使用统一控件；功能不变；右键菜单统一；视图切换记忆；错误对话框统一风格；既有单测全绿。

## 3.12 Phase 12：Editor

**目标**：改造编辑器，新增多 Tab + Modified Indicator + UTF-8 + Undo/Redo。

**前置依赖**：Phase 2 / Phase 3 / Phase 10。

**技术方案**：
1. **editor.c 改造**：
   - **TabBar**：顶部多 Tab 标签栏，复用 `CTRL_TAB`，每 Tab 显示文件名 + Modified Indicator（●）。
   - **LineNumber**：左侧行号，复用 `font_draw_text`。
   - **EditorArea**：编辑区，复用 `CTRL_TEXTAREA`，语法高亮保留。
   - **StatusBar**：底部光标位置/编码/修改指示，复用 `CTRL_LABEL`。
2. **多 Tab 支持**：每 Tab 对应一个文件，独立缓冲区，未保存文件 Tab 显示 ●。
3. **UTF-8 编码**：以 UTF-8 读写文件，正确显示中文（复用 `font_draw_text`）；非 UTF-8 文件尝试自动检测编码或提示选择。
4. **Undo/Redo**：撤销栈 + 重做栈，Ctrl+Z 撤销 / Ctrl+Y 或 Ctrl+Shift+Z 重做。
5. **保存**：Ctrl+S 保存 / Ctrl+Shift+S 另存为，保存后 Modified Indicator 消失。
6. **功能不变**：编辑/语法高亮/文件读写业务功能保持不变。
7. **文件保存失败**：磁盘满或权限不足时弹出统一错误对话框，Modified Indicator 保留。

**改动文件**：editor.c / editor.h。

**验收点**：多 Tab 显示 + Modified 标记；UTF-8 中文正确；Undo/Redo 正确；Ctrl+S 保存后标记消失；功能不变；既有单测全绿。

## 3.13 Phase 13：Terminal

**目标**：改造终端，新增多 Tab + 统一布局。

**前置依赖**：Phase 2 / Phase 3 / Phase 10。

**技术方案**：
1. **terminal.c 改造**：
   - **TabBar**：顶部标签栏，复用 `CTRL_TAB`，每 Tab 独立 shell 会话。
   - **TerminalOutput**：输出区，复用 `font_draw_text`，保留既有滚动/历史。
   - **Prompt**：提示符，复用 `font_draw_text`。
   - **StatusBar**：底部当前路径/退出码，复用 `CTRL_LABEL`。
2. **多 Tab 支持**：新建 Tab 启动独立 shell 会话，关闭 Tab 终止 shell。
3. **功能不变**：命令执行/shell 交互/Python REPL 业务功能保持不变。
4. **统一控件**：Tab/StatusBar 从 control.h 获取。
5. **shell 异常退出**：状态栏显示退出码，Tab 保留可关闭。

**改动文件**：terminal.c / terminal.h。

**验收点**：多 Tab 独立 shell；统一布局；功能不变；shell 异常退出显示退出码；既有单测全绿。

## 3.14 Phase 14：DevStudio / Task Manager / Settings

**目标**：改造 DevStudio/TaskMgr/Settings，统一视觉与控件，Settings 采用 macOS System Settings 风格。

**前置依赖**：Phase 2 / Phase 3 / Phase 10。

**技术方案**：
1. **devstudio.c 改造**：使用 control.h 控件 + Theme 令牌，视觉与桌面一致。
2. **taskmgr.c 改造**：进程列表/资源占用使用 `CTRL_LISTBOX` + Theme 令牌，视觉统一。
3. **Settings 新增/改造**：
   - macOS System Settings 风格：Sidebar（侧边栏分类：外观/显示器/声音/网络/用户/应用/系统）+ Content（设置内容）。
   - Sidebar 复用 `CTRL_TREEVIEW`，Content 复用 `CTRL_PANEL` + 各类控件。
   - 设置项：主题模式（深/浅）/ 模糊分级（0-3）/ 动画开关 / 降低动画 / Dock 固定应用 / 视图偏好。
   - 设置写入 `~/.fsos/settings.conf`，启动时读取。
4. **功能不变**：DevStudio/TaskMgr/Settings 业务功能保持不变，仅统一视觉。
5. **禁止旧视觉风格**：改造后不出现旧视觉硬编码，均经 Theme API / Control System。

**改动文件**：devstudio.c / taskmgr.c；新增或改造 settings.c / settings.h。

**验收点**：DevStudio/TaskMgr 视觉统一；Settings Sidebar+Content 布局；设置项可配置且持久化；功能不变；既有单测全绿。

## 3.15 Phase 15：Platform Abstraction Layer

**目标**：新增 platform/ 目录，集中收敛平台差异（Path API + Platform API + Permission API）。

**前置依赖**：Phase 1-14（业务模块完成，可开始收敛 #ifdef）。

**技术方案**：
1. **新增 first/platform/ 目录**：
   - `path.h` / `path.c`：Path API（`path_join` / `path_normalize` / `path_get_home` / `path_get_temp` / `path_get_separator` / `path_is_absolute`）。
   - `platform.h` / `platform.c`：Platform API（`platform_open_file` / `platform_save_file` / `platform_launch_process` / `platform_clipboard_get` / `platform_clipboard_set` / `platform_notify` / `platform_get_env`）。
   - `permission.h` / `permission.c`：Permission API（`permission_request` / `permission_check`）。
   - `host_fsos.c`：FSOS 裸机原生实现（直接内核调用）。
   - `host_win.c`：Windows 桥接（`ShellExecute` / `OpenClipboard` / UAC `ShellExecute "runas"`）。
   - `host_mac.c`：macOS 桥接（`open` / `NSPasteboard` / Sandbox `AuthorizationCopyRights`）。
   - `host_linux.c`：Linux 桥接（`xdg-open` / `xclip` / `pkexec` sudo）。
2. **host_platform_t 枚举**：HOST_FSOS / HOST_WINDOWS / HOST_MACOS / HOST_LINUX，`host_get_platform()` 按 `host_platform.py` / `detect_host.cmake` 探测结果返回。
3. **#ifdef 收敛**：扫描业务模块散落的 `#ifdef _WIN32` / `#ifdef __APPLE__` / `#ifdef __linux__`，迁移至 platform/ 对应 host_*.c 实现，业务代码经 PAL 调用。
4. **FSOS 裸机实现**：`host_fsos.c` 提供原生实现（直接内核调用），不依赖宿主操作系统。
5. **宿主桥实现**：`host_win.c` / `host_mac.c` / `host_linux.c` 桥接至宿主原生能力。
6. **宿主能力不可用**：返回不支持错误码或回退至内置实现，不崩溃。
7. **权限请求被拒绝**：中止操作，返回权限拒绝错误。

**改动文件**：新增 first/platform/ 目录（path.h/c / platform.h/c / permission.h/c / host_fsos.c / host_win.c / host_mac.c / host_linux.c）；业务模块散落 #ifdef 收敛至 PAL。

**验收点**：业务模块不出现散落 #ifdef；Path API 跨平台正确；Platform API 桥接宿主原生；Permission API 显式提权；FSOS 裸机使用原生实现；既有单测全绿。

## 3.16 Phase 16：Windows / macOS / Linux Host Compatibility

**目标**：FSOS 工具/应用在 Win/macOS/Linux 宿主运行，构建产物等价，Command Key Mapping。

**前置依赖**：Phase 15（PAL）。

**技术方案**：
1. **宿主兼容范围**：FSOS 工具/应用经 PAL 在 Win/macOS/Linux 宿主运行，构建工具链复用 cross_platform 成果。
2. **构建产物等价**：三平台构建产出的可引导镜像功能等价（`fsos.py build` + `build_config.py` + `kernel_build.py`），启动哨兵 `FSOS_BOOT_OK` 均出现。
3. **GUI 应用宿主运行**：FSOS GUI 应用在宿主平台运行时经 PAL 使用宿主原生窗口/输入/剪贴板能力，或回退至内置渲染。
4. **Command Key Mapping**：
   - event_queue.c 新增 `event_map_command_key(int key)`：macOS 宿主映射为 Cmd / Win/Linux/FSOS 映射为 Ctrl。
   - 应用快捷键（Ctrl+C/V/X/Z/S/A 等）经 `event_map_command_key` 统一，macOS 下自动变为 Cmd+C/V/X/Z/S/A。
5. **不破坏裸机优先**：宿主兼容代码经 PAL 隔离，裸机路径不引入宿主依赖，性能与稳定性不受影响。
6. **宿主平台能力缺失**：PAL 回退至该平台最接近能力或禁用该功能（如 Linux 无 UAC → 使用 sudo 或禁用提权）。

**改动文件**：event_queue.c（Command Key Mapping）；first/tools/ 构建配置扩展；PAL 模块。

**验收点**：三平台构建产物等价 + 启动哨兵出现；GUI 应用宿主运行；Command Key Mapping 正确；裸机性能不受影响；既有单测全绿。

## 3.17 Phase 17：Installer / Updater / Uninstaller

**目标**：完整跨平台安装/更新/卸载系统，含版本检查/下载/校验/备份/回滚/进度。

**前置依赖**：Phase 15（PAL）/ Phase 16（Host Compat）。

**技术方案**：
1. **installer.c 扩展**：复用既有图形安装向导，扩展至四平台（Win MSI / macOS DMG / Linux AppImage / FSOS ISO）。
2. **新增 updater.h / updater.c**：
   - `updater_check_version(current, &latest)`：复用网络栈或宿主能力查询最新版本。
   - `updater_download(url, dst, progress_cb)`：下载至临时目录，支持断点续传/取消，进度回调。
   - `updater_verify(path, signature)`：校验签名/哈希，失败拒绝安装 + 删除已下载包。
   - `updater_backup(backup_path)`：复制当前版本至备份目录。
   - `updater_install(package_path)`：安装新版本。
   - `updater_rollback(backup_path)`：失败时恢复备份版本。
   - `updater_run(url, signature)`：完整流程（check → download → verify → backup → install → verify_install），失败回滚。
   - `update_stage_t` 状态机：check / download / verify / backup / install / verify_install / rollback / done / failed。
3. **新增 uninstaller.h / uninstaller.c**：
   - `uninstaller_run(complete)`：complete=1 清理所有（含用户配置），complete=0 保留用户文档/配置。
   - `uninstaller_complete()`：完全卸载清理所有相关文件。
4. **权限提升**：安装/更新/卸载经 `permission_request(PERM_INSTALL/UNINSTALL)` 显式请求。
5. **进度反馈**：下载/安装/卸载显示进度条（`CTRL_PROGRESSBAR`）+ 取消按钮。
6. **回滚失败**：回滚也失败时提示严重错误 + 引导手动恢复（使用安装介质）。
7. **交互流程**：用户检查更新 → 提示更新可用 → 确认 → 权限请求 → 下载 → 校验 → 备份 → 安装 → 验证 → 完成/回滚。

**改动文件**：installer.c / installer.h；新增 updater.h / updater.c / uninstaller.h / uninstaller.c。

**验收点**：四平台安装器可用；版本检查正确；下载+校验失败拒绝；备份+回滚正确；卸载保留用户文档；权限显式请求；进度反馈+取消；既有单测全绿。
---

# 四、关键架构决策

## 4.1 Dock Hybrid 设计决策

**决策**：Dock 采用 macOS 风格居中悬浮，不全宽贴边；窗口最大化下边界贴屏底，Dock 悬浮于窗口之上。

**理由**：
- spec 5.7.1 明确要求 Dock 居中悬浮、左右可见壁纸、禁止全宽贴边。
- gui_macos_style 已交付此改造（taskbar.c 已改造为 Dock），本期复用。
- macOS 风格中窗口最大化下边界贴屏底，Dock 悬浮叠加于窗口之上是标准行为，避免窗口内容被 Dock 遮挡时 Dock 仍可点。

**替代方案（已否决）**：
- Windows 全宽任务栏 + 窗口下边界避开任务栏：与 macOS 主方向冲突，否决。
- Dock 占据工作区底部（窗口下边界避开 Dock）：浪费屏幕空间，且 macOS 标准行为是悬浮叠加，否决。

**影响**：`taskbar_get_rect` 返回 Dock 实际矩形（居中悬浮）；wm.c workarea 计算时窗口下边界贴屏底（不避开 Dock），Dock 悬浮叠加。

## 4.2 Launcher 混合形态决策

**决策**：Launcher 集成 Spotlight + Launchpad + Start 三种形态，经 `launcher_mode_t` 切换；Start 形态复用 `startmenu.c` 子模块。

**理由**：
- spec 5.8.1 明确要求三种形态混合。
- 复用 startmenu.c 避免重写 Start 形态，降低改造风险。
- Spotlight 与 Launchpad 为新增形态，独立实现于 launcher.c。

**替代方案（已否决）**：
- 三种形态独立模块（spotlight.c / launchpad.c / startmenu.c）：模块碎片化，状态同步复杂，否决。
- 仅实现 Start 形态（弃 Spotlight/Launchpad）：不满足 spec 5.8.1，否决。

**影响**：新增 launcher.h/c；startmenu.c 可能微调接口以作为子模块；event_queue 新增 PRIO_LAUNCHER 优先级。

## 4.3 模糊分级策略决策

**决策**：4 级模糊分级（Level 0/1/2/3），裸机默认 Level 1（半透明纯色），LFB 默认 Level 2（轻模糊）；帧率监测驱动自动降级/升级。

**理由**：
- spec 4.1.7 裸机性能优先，默认 ≤ Level 1。
- spec 5.2.1.6 要求 4 级定义 + 运行时可配置。
- 帧率监测自动降级避免性能不足时帧率下降，滞后升级避免抖动。

**替代方案（已否决）**：
- 固定 Level 0（纯色无模糊）：视觉退化，不满足 spec 5.2.1.6，否决。
- 固定 Level 3（强模糊）：裸机性能不允许，否决。
- 仅手动切换（无自动降级）：性能不足时无法自适应，否决。

**影响**：theme_api.h 新增 `blur_level_t` + `theme_get/set_blur_level`；compositor.c 新增帧率监测；`theme_get_blur_radius` 改为按 level 返回。

## 4.4 Window Snap 实现决策

**决策**：新增独立 `win_snap.h/c` 模块，`app_t` 新增 `snap_region` 字段（向后兼容）；wm.c 主循环拖动段插入 Snap 检测。

**理由**：
- spec 5.4.1.10 要求 Snap（左/右半屏 + 四角四分之一 + 顶部最大化 + 预览）。
- 独立模块避免污染 window.c/wm.c，可独立测试与回滚。
- `app_t.snap_region` 字段默认 SNAP_NONE，既有应用不修改即可运行（向后兼容）。
- wm.c 主循环拖动段已存在，插入 `win_snap_on_drag` 调用改动最小。

**替代方案（已否决）**：
- Snap 逻辑内联 wm.c：污染主循环，难以独立测试，否决。
- 复用 maximized 字段表示 Snap：语义混淆，还原逻辑复杂，否决。
- Snap 不支持四角四分之一：不满足 spec 5.4.1.10，否决。

**影响**：新增 win_snap.h/c；window.h 中 app_t 新增 snap_region 字段；wm.c 主循环拖动段插入 Snap 调用；wm_constrain 在 Snap 状态下跳过钳制。

## 4.5 Platform Abstraction 层次决策

**决策**：新增 `first/platform/` 目录，三层 API（Path / Platform / Permission）+ 四宿主桥接（host_fsos/win/mac/linux.c）；业务模块散落 #ifdef 收敛至 PAL。

**理由**：
- spec 5.15.1.1 要求平台差异集中在 platform/ 目录，禁止散落 #ifdef。
- 三层 API 分离职责：Path（路径操作）/ Platform（系统能力）/ Permission（权限）。
- 四宿主桥接对应 FSOS 裸机 + Win + macOS + Linux，FSOS 裸机使用内核原生实现。
- 复用 `host_platform.py` / `detect_host.cmake` 已有宿主探测成果。

**替代方案（已否决）**：
- 单一 platform.h 包含所有 API：接口臃肿，职责不清，否决。
- 仅 Win/macOS/Linux 桥接（无 FSOS 裸机）：裸机环境无宿主可依赖，需原生实现，否决。
- #ifdef5 保留散落：不满足 spec 5.15.1.1，否决。

**影响**：新增 first/platform/ 目录（7 个文件）；业务模块散落 #ifdef 迁移至 PAL；构建配置按宿主选择 host_*.c。

## 4.6 Legacy Compatibility Layer 决策

**决策**：新增 `legacy_compat.h/c`，旧 gui.h API（`gui_title_bar` / `gui_button` / `gui_textbox` / `gui_dialog_*`）委托至新 Control System + Theme API；旧应用不修改即可运行。

**理由**：
- spec 4.5.2 要求旧 GUI API 与新 Framework 共存期间优先增加兼容层而非删除旧 API。
- 旧应用（如未改造的 filemgr/editor/terminal）可经兼容层逐步统一视觉，不阻断。
- 委托模式保证旧 API 语义不变，仅视觉统一。

**替代方案（已否决）**：
- 一次性删除旧 API 强制应用改造：违反 spec 4.5.2，破坏稳定性，否决。
- 旧 API 保持原实现（不委托）：视觉无法统一，否决。

**影响**：新增 legacy_compat.h/c；gui.c 改为委托至 control.h。

## 4.7 动画池容量决策

**决策**：`ANIM_POOL_SIZE` 从 16 提升至 24。

**理由**：
- 评估 Launcher 展开（1）+ Dock 多图标放大（5）+ Snap 预览（1）+ 窗口动画（4）+ Hover/ButtonPress（多）同时活跃场景。
- 16 可能不足导致 ANIM_INVALID 返回，动画跳变。
- 24 提供余量，内存开销可控（每实例约 40 字节，24×40=960B）。

**替代方案（已@已否决）**：
- 保持 16：可能不足，否决。
- 提升至 32：余量过大，浪费内存，否决。

**影响**：animation.h `ANIM_POOL_SIZE` 改为 24。

## 4.8 Surface Cache 启用策略决策

**决策**：Surface Cache 仅 LFB 路径启用（容量 ≤ 4MB），8bpp 不启用（节省内存）。

**理由**：
- spec 4.1.3 内存占用 8bpp ≤ 2MB / LFB ≤ 8MB，8bpp 内存预算紧。
- 8bpp 屏幕分辨率低（320x200），全屏重绘开销小，Surface Cache 收益有限。
- LFB 高分辨率（≥1920x1080）静态窗口重复合成开销大，Surface Cache 收益显著。

**替代方案（已否决）**：
- 8bpp 也启用：内存预算紧，收益有限，否决。
- LFB 也不启用：性能浪费，否决。

**影响**：surface_cache.c 在 8bpp 路径下 `surface_cache_get` 恒返回 NULL。

## 4.9 Command Key Mapping 实现决策

**决策**：event_queue.c 新增 `event_map_command_key(int key)`，按 `host_get_platform()` 返回 Cmd（macOS）/ Ctrl（Win/Linux/FSOS）。

**理由**：
- spec 5.16.1.4 要求 macOS 宿主映射 Cmd，其他映射 Ctrl。
- 在事件队列层映射，应用代码统一使用 `event_map_command_key(KEY_C)` 等宏，无需感知宿主。
- FSOS 裸机映射 Ctrl（无 Cmd 键）。

**影响**：event_queue.h/c 新增 `event_map_command_key`；应用快捷键改用映射后键值。

## 4.10 更新器状态机决策

**决策**：更新器采用 9 阶段状态机（check → download → verify → backup → install → verify_install → done/failed/rollback），每步失败可回滚。

**理由**：
- spec 5.17.1.5 要求按 校验→备份→安装→验证 顺序执行，每步失败可回滚。
- 状态机模式清晰，每阶段可独立测试与回滚。
- 回滚失败时提示严重错误 + 引导手动恢复，避免系统不可启动。

**替代方案（已否决）**：
- 无状态机（线性流程）：失败处理混乱，难以回滚，否决。
- 无 verify_install 阶段：安装后不验证可能留下损坏版本，否决。

**影响**：updater.h/c 按 `update_stage_t` 状态机实现；`updater_run` 编排完整流程。

---

# 五、改造影响范围

## 5.1 改动文件清单

### 5.1.1 修改的既有文件

| 文件 | 改动 Phase | 改动内容 |
|------|-----------|---------|
| first/user/theme_api.h | Phase 2 | 新增 `blur_level_t` 枚举 + `theme_get/set_blur_level` 声明 + `TOKEN_CATEGORY_BLUR_LEVEL` + FSOS Identity 令牌 |
| first/user/theme.c | Phase 2 | 浅色主题色板 + `g_blur_level` + `theme_get/set_blur_level` 实现 + `theme_get_blur_radius` 改按 level |
| first/user/window.h | Phase 4 | `app_t` 新增 `snap_region` 字段 + `snap_region_t` 枚举 |
| first/user/window.c | Phase 4 | `wm_constrain` 在 Snap 状态下跳过钳制 |
| first/user/wm.c | Phase 4 / Phase 8 | 主循环拖动段插入 Snap 检测 + Launcher 事件分发 + 应用回调异常隔离 |
| first/user/compositor.c | Phase 5 | Surface Cache 集成 + 帧率监测 + 动画脏区合并 |
| first/user/compositor.h | Phase 5 | Surface Cache 接口声明 |
| first/user/animation.h | Phase 9 | `anim_type_t` 追加 4 项 + `anim_set/get_reduced` 声明 + `ANIM_POOL_SIZE` 24 |
| first/user/animation.c | Phase 9 | reduced 模式实现 + 池容量调整 |
| first/user/control.h | Phase 10 | 控件接口补齐声明 |
| first/user/control.c | Phase 10 | TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 实现补齐 |
| first/user/event_queue.h | Phase 8 / Phase 16 | `PRIO_LAUNCHER` 优先级 + `event_map_command_key` 声明 |
| first/user/event_queue.c | Phase 8 / Phase 16 | `PRIO_LAUNCHER` 分发 + Command Key Mapping 实现 |
| first/user/shell.c | Phase 6 | 顶栏状态指示扩展 + 右键菜单统一控件 |
| first/user/taskbar.c | Phase 7 | 相邻图标连带放大 + 配置化固定应用 |
| first/user/startmenu.c | Phase 8 | 可能微调接口作为 Launcher 子模块 |
| first/user/gui.c | Phase 10 | 委托至 control.h |
| first/user/filemgr.c | Phase 11 | Sidebar/Toolbar/Breadcrumb/Content/StatusBar/ContextMenu/Dialog 统一布局 |
| first/user/editor.c | Phase 12 | 多 Tab + Modified Indicator + UTF-8 + Undo/Redo |
| first/user/terminal.c | Phase 13 | 多 Tab + 统一布局 |
| first/user/devstudio.c | Phase 14 | 统一控件 + Theme 令牌 |
| first/user/taskmgr.c | Phase 14 | 统一控件 + Theme 令牌 |
| first/user/installer.c | Phase 17 | 扩展四平台安装向导 |
| first/user/installer.h | Phase 17 | 扩展接口声明 |
| first/tools/fsos.py 等 | Phase 15-17 | PAL 构建配置 + 安装包打包 |

### 5.1.2 新增文件

| 文件 | 所属 Phase | 职责 |
|------|-----------|------|
| first/user/font.h | Phase 3 | 统一字体接口声明 |
| first/user/font.c | Phase 3 | 统一字体接口实现（委托 cjk_* + Glyph Cache） |
| first/user/glyph_cache.h | Phase 3 | Glyph Cache 接口声明 |
| first/user/glyph_cache.c | Phase 3 | Glyph Cache LRU 实现 |
| first/user/win_snap.h | Phase 4 | Window Snap 接口声明 |
| first/user/win_snap.c | Phase 4 | Window Snap 触发/预览/提交实现 |
| first/user/surface_cache.h | Phase 5 | Surface Cache 接口声明 |
| first/user/surface_cache.c | Phase 5 | Surface Cache LRU 实现 |
| first/user/launcher.h | Phase 8 | Launcher 接口声明 |
| first/user/launcher.c | Phase 8 | Launcher Spotlight+Launchpad+Start 实现 |
| first/user/legacy_compat.h | Phase 10 | Legacy Compat Layer 声明 |
| first/user/legacy_compat.c | Phase 10 | * 旧 gui.h API 委托至 Control System |
| first/user/settings.h | Phase 14 | Settings 应用声明 |
| first/user/settings.c | Phase 14 | Settings Sidebar+Content 实现 |
| first/user/updater.h | Phase 17 | 更新器接口声明 |
| first/user/updater.c | Phase 17 | 更新器状态机实现 |
| first/user/uninstaller.h | Phase 17 | 卸载器接口声明 |
| first/user/uninstaller.c | Phase 17 | 卸载器实现 |
| first/platform/path.h | Phase 15 | Path API 声明 |
| first/platform/path.c | Phase 15 | Path API 实现 |
| first/platform/platform.h | Phase 15 | Platform API 声明 |
| first/platform/platform.c | Phase 15 | Platform API 调度 |
| first/platform/permission.h | Phase 15 | Permission API 声明 |
| first/platform/permission.c | Phase 15 | Permission API 实现 |
| first/platform/host_fsos.c | Phase 15 | FSOS 裸机原生实现 |
| first/platform/host_win.c | Phase 15 | Windows 桥接 |
| first/platform/host_mac.c | Phase 15 | macOS 桥接 |
| first/platform/host_linux.c | Phase 15 | Linux 桥接 |

## 5.2 不改动文件清单

| 文件 | 不改动原因 |
|------|-----------|
| first/user/cjk.c / cjk.h / cjk_font.h | 字形数据不重造，仅优化呈现（font.h/c 委托） |
| first/user/icon.c / icon.h | 统一图标渲染器已完备，复用 |
| first/user/sidebar.c / sidebar.h | 系统浮动面板已完备，复用 |
| first/user/pinyin.c / pinyin.h | 拼音输入法不在本需求范围 |
| first/user/vm.c / vm.h / vscode.c / vscode.h | VM/VSCode 不在本需求范围 |
| first/user/disktool.c / disktool.h | 磁盘工具业务逻辑不变 |
| first/user/lang.c / lang.h | 语言运行时不变 |
| first/user/module.c / module.h / mod_abi.h | 模块系统不变 |
| first/user/safe_callback.c / safe_callback.h | 安全回调机制复用，不改 |
| first/user/aurora_wallpaper.h / aurora_wallpaper_full.h | 壁纸数据不变 |
| first/user/desktop.cpp / desktop.h | 桌面 C++ 接口不变（shell.c 复用） |
| first/user/app.c / app.h | 应用主循环不变（wm.c 内部改造） |
| first/kernel/ | 内核与底层驱动不变 |
| first/boot/ | 引导不变 |
| first/tools/fsos.py 主流程 | 构建命令不变，仅扩展配置 |

## 5.3 改动风险评估

**风险分级**：🟢 低风险（新增模块/枚举追加）/ 🟡 中风险（既有文件扩展）/ 🔴 高风险（核心模块改造）

| 改动 | 风险 | 缓解措施 |
|------|------|---------|
| theme.c 新增模糊分级 + 浅色主题 | 🟡 中 | 既有深色主题分支保留，新分支独立；切换后全屏重绘 |
| app_t 新增 snap_region 字段 | 🟢 低 | 默认 SNAP_NONE，既有应用不修改即可运行 |
| wm.c 主循环插入 Snap/Launcher | 🔴 高 | Snap/Launcher 拖动段独立函数调用，失败时回退正常拖动；分阶段灰度 |
| compositor.c Surface Cache 集成 | 🟡 中 | 8bpp 不启用，LFB 命中失败回退正常合成 |
| animation.h 池容量 16→24 | 🟢 低 | 仅数组扩容，无语义变更 |
| control.c 控件实现补齐 | 🟡 中 | 既有控件分支保留，新增分支独立 |
| event_queue 新增 PRIO_LAUNCHER | 🟢 低 | 枚举追加，分发逻辑扩展 |
| gui.c 委托至 control.h | 🟡 中 | 旧 API 语义不变，仅视觉统一；经 legacy_compat 渐进 |
| filemgr/editor/terminal/devstudio/taskmgr 改造 | 🟡 中 | 业务功能不变，仅视觉统一；分应用独立改造可回滚 |
| platform/ 新增目录 + #ifdef 收敛 | 🟡 中 | 业务模块经 PAL 调用，#ifdef 迁移逐步进行 |
| installer/updater/uninstaller 扩展 | 🟡 中 | 既有安装向导复用，新增 updater/uninstaller 独立模块 |

---

# 六、验证策略

## 6.1 每 Phase 验证检查清单

每个 Phase 完成后必须通过以下检查：

1. **编译验证**：`python first/tools/fsos.py build` 编译通过，无 warning。
2. **单测全绿**：既有单测全部通过，无回归。
;3. **QEMU 启动验证**：`python first/tools/fsos.py verify --timeout 25 --no-gdb` QEMU 启动成功，启动哨兵 `FSOS_BOOT_OK` 出现。
4. **阶段功能验证**：该 Phase 引入的新功能在 QEMU 中可观察验证（如 Phase 2 主题切换、Phase 4 Snap 拖动、Phase 8 Launcher 唤起等）。
5. **回归检查**：既有功能（窗口管理/Dock/顶栏/桌面图标/应用启动/编辑器/终端等）无回归。
6. **8bpp + LFB 双路径**：分别在 8bpp mode13h 与 LFB 32bpp 路径下验证，布局/交互一致，视觉差异仅限能力降级项。
7. **内存占用**：GUI 总内存 8bpp ≤ 2MB / LFB ≤ 8MB（经 `verify_gui.py` 或手动估算）。
8. **帧率**：LFB 路径下含动画交互场景帧率 ≥ 30 FPS，空闲无重绘。

## 6.2 阶段性回归测试矩阵

| 验证维度 | 验证方法 | 适用 Phase |
|---------|---------|-----------|
| 主题令牌查询 | 单测 + QEMU 观察深/浅主题切换 | Phase 2+ |
| 模糊分级 | QEMU 观察 LFB 模糊效果 + 8bpp 降级 + 帧率监测自动降级 | Phase 2/5+ |
| 中英混排文本 | 单测 + QEMU 观察桌面/窗口中文显示 | Phase 3+ |
| Glyph Cache 命中率 | 性能测试（重复绘制同一字形统计命中） | Phase 3+ |
| 窗口生命周期 | 单测 + QEMU 创建/销毁/移动/缩放/最小化/最大化/还原/关闭 | Phase 4+ |
| Window Snap | QEMU 拖动至左/右/上/四角观察预览+贴靠 | Phase 4+ |
| 应用回调异常隔离 | 注入异常 draw 回调观察窗口关闭+桌面正常 | Phase 4+ |
| 局部重绘 | 性能测试（单窗口内容变化仅重绘该区域） | Phase 5+ |
| Surface Cache 命中 | 性能测试（静态窗口重复合成统计命中） | Phase 5+ |
| 顶栏/图标/壁纸 | QEMU 观察顶栏+右侧图标+壁纸 | Phase 6+ |
| 右键菜单 | QEMU 右键桌面观察菜单 | Phase 6+ |
| Dock 放大/运行指示 | QEMU 悬停 Dock 图标观察放大+圆点 | Phase 7+ |
| Launcher 三模式 | QEMU 唤起 Spotlight/Launchpad/Start 观察 | Phase 8+ |
| 动画播放/关闭/reduced | QEMU 观察动画 + Settings 切换开关 | Phase 9+ |
| 控件统一视觉 | QEMU 观察各应用控件风格一致 | Phase 10+ |
| 键盘可达 | QEMU 仅用键盘操作控件 | Phase 10+ |
| 旧 API 兼容 | 旧应用3 gui.h API 应用运行正常 | Phase 10+ |
| 文件管理器布局 | QEMU 打开文件管理器观察统一布局 | Phase 11+ |
| 编辑器多 Tab/Undo/UTF-8 | QEMU 编辑器打开多文件+中文+撤销 | Phase 12+ |
| 终端多 Tab | QEMU 终端新建多 Tab | Phase 13+ |
| DevStudio/TaskMgr/Settings | QEMU 打开应用观察统一视觉 | Phase 14+ |
| PAL 跨平台 | 三平台构建产物等价 + 启动哨兵 | Phase 15+ |
| Command Key Mapping | macOS 宿主验证 Cmd 映射 | Phase 16+ |
| 安装/更新/卸载 | 各平台运行安装器 + 更新流程 + 卸载保留用户文档 | Phase 17 |

## 6.3 最终验收标准

1. **17 Phase 全部完成**：每 Phase 编译/#编译/测试/回归通过。
2. **DFX 约束全满足**：
   - 性能：LFB ≥ 30 FPS / 空闲无重绘 / 局部重绘 / 内存 8bpp ≤ 2MB / LFB ≤ 8MB / 动画不耗 CPU / 字体渲染不瓶颈 / 响应延迟 ≤ 1-2 帧 / 裸机默认 BlurLevel ≤ 1 / 缓存命中B.   - 可靠性：不崩溃 / 无闪烁 / 降级一致 / 异常恢复 / 更新回滚。
   - 安全性：电源防误触 / 权限显式 / 更新包校验。
   - 可维护性：视觉参数集中 / 控件复用 / 平台差异集中 / snake_case / 分阶段可验证 / 回归F.   - 兼容性：不破坏既有子系统 / 旧 GUI API 兼容 / 既有特性复用 / 显示模式兼容 / 构建流程不变 / 跨平台产物等价。
3. **设计方向达成**：70% macOS + 20% Windows + 10% FSOS Identity 视觉风格可观察。
4. **既有功能无回归**：ui_polish / modern_ui / hires / gui_framework / gui_macos_style / gui_visual_align / cross_platform 已交付能力全部保持。

## 6.4 回滚策略

- **每 Phase 可回滚**：每 Phase 改动独立提交，失败时 `git revert` 回滚至上一 Phase。
- **新增模块可删除**：font/glyph_cache/win_snap/surface_cache/launcher/legacy_compat/updater/uninstaller/platform/ 为新增模块，回滚时直接删除不影响既有功能。
- **既有文件扩展可还原**：theme/window/wm/compositor( /animation/control/event_queue/shell/taskbar/gui/filemgr/editor/terminal/devstudio/taskmgr/installer 的扩展均为增量，回滚时还原至扩展前版本。
- **枚举追加可还原**：新增枚举项追加在末尾，回滚时删除新增项不影响既有值。
- **app_t 字段可还原**：`snap_region` 字段删除后既有应用不感知（默认行为不变）。
- **分阶段灰度**：高风险改动（wm.c 主循环 Snap/Launcher 集成）可经配置开关灰度启用，失败时关闭开关回退。
- **构建可回滚**：构建配置扩展（PAL host_*.c 选择）可经 cmake 选项关闭，回退至既有 #ifdef 路径。

---

# 七、实施路线图总结

## 7.1 优先级分层

| 层级 | Phase | 内容 | 优先级 |
|------|-------|------|--------|
| **基础设施层** | Phase 1-5 | 架构分析 / Theme / Font / WM / Compositor | **必须先完成** |
| **桌面外壳层** | Phase 6-9 | Shell / Dock / Launcher / Animation | 依赖基础设施 |
| **控件与应用层** | Phase 10-14 | Control / FileMgr / Editor / Terminal / DevStudio | 依赖桌面外壳 |
| **跨平台与交付层** | Phase 15-17 | PAL / Host Compat / Installer | 依赖应用层 |

## 7.2 第一次重点完成

按 spec 要求，第一次重点完成：
1. **Phase 1（架构分析）**：产出架构现状分析文档 + 17 Phase 映射表，无代码变更。
2. **Phase 2（Theme Foundation）**：扩展 Theme API 至完整设计令牌体系 + 模糊分级 4 级 + 浅色主题 + FSOS Identity。

再据实际情况进入：
3. **Phase 3（Font）或 Phase 4（Window Manager）**：视字体基础设施是否需修复决定先后。

## 7.3 关键里程碑

- **M1（Phase 5 完成）**：基础设施层就绪，Theme/Font/WM/Compositor 稳定，可开始桌面外壳层。
- **M2（Phase 9 完成）**：桌面外壳层就绪，Shell/Dock/Launcher/Animation 完整，可开始控件与应用层。
- **M3（Phase 14 完成）**：控件与应用层就绪，所有应用统一视觉，可开始跨平台与交付层。
- **M4（Phase 17 完成）**：全部分阶段完成，17 Phase 验收通过，DFX 约束全满足，设计方向达成。

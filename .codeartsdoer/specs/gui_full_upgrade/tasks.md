# FSOS GUI Framework 全面升级 - 编码任务规划

> 本文档将 `gui_full_upgrade` 的技术设计方案转化为可执行、可验收的任务清单。
> **设计方向**：70% macOS + 20% Windows 11 + 10% FSOS Identity
> **覆盖范围**：17 个 Phase（架构分析 → Theme → Font → WM → Compositor → Shell → Dock → Launcher → Animation → Control → FileMgr → Editor → Terminal → DevStudio/TaskMgr/Settings → PAL → Host Compat → Installer/Updater）
> **核心约束**：不破坏现有功能 / 稳定性优先 / Theme API 复用 / snake_case 命名 / 零签名变更 / 每 Phase 可编译可测试可回滚 / 裸机性能优先
> **基础**：在 gui_framework / gui_macos_style / gui_visual_align / cross_platform 已交付成果之上增量扩展
> **改造范围**：`first/user/` 目录下既有模块扩展 + 新增模块；`first/platform/` 新增目录
> **不改动文件**：cjk.c/cjk.h/cjk_font.h / icon.c/icon.h / sidebar.c/sidebar.h / pinyin.* / vm.* / vscode.* / disktool.* / lang.* / module.* / safe_callback.* / aurora_wallpaper*.h / desktop.cpp/desktop.h / app.c/app.h / first/kernel/ / first/boot/
> **命名约束**：所有新增 C 函数使用 snake_case（如 dock_magnify、launcher_open、win_snap_on_drag、path_join、platform_open_file）
> **令牌约束**：所有颜色/圆角/间距/模糊必须经 Theme API（theme_get_color/theme_get_radius/theme_get_padding/theme_get_metric/theme_get_blur_level）获取，禁止硬编码魔法数
> **执行顺序**：严格按 Phase 1→17 顺序推进，每完成一个阶段：编译→测试→检查回归→再进入下一阶段
> **优先级分层**：基础设施层（P1-5）→ 桌面外壳层（P6-9）→ 控件应用层（P10-14）→ 跨平台交付层（P15-17）
> **第一次重点完成**：Phase 1（架构分析）+ Phase 2（Theme Foundation），再据实际情况进入 Phase 3（Font）或 Phase 4（Window Manager）

---

## 1. Phase 1：架构分析（无代码变更，产出分析文档）

> 盘点当前 GUI 架构现状，明确已交付能力与缺口，产出 17 Phase 映射表。
> 前置依赖：无。
> 本组任务仅产出分析文档，不修改任何代码，构建状态不变。

### 1.1 扫描 first/user/ 全部 C/H 文件并按模块归类
- [ ] 扫描 `first/user/` 目录下全部 64 个 C/H 文件，按模块归类（Theme/Font/WM/Compositor/Shell/Dock/Launcher/Animation/Control/Input/Apps/PAL/Installer），记录每个文件的职责、行数、关键接口

### 1.2 对照已实现功能表标注每模块匹配度
- [ ] 对照 design.md §1.1 已实现功能表（52 项 100% 匹配 + 13 项需扩展），标注每模块的匹配度（100%/75%/50%/25%），明确已交付能力与缺口

### 1.3 产出 architecture_analysis.md 架构现状分析文档
- [ ] 在 `.codeartsdoer/specs/gui_full_upgrade/architecture_analysis.md` 产出架构现状分析文档，包含：已交付模块清单 + 缺口模块清单 + 17 Phase 映射表 + 每 Phase 前置依赖与可验证产出

### 1.4 标注既有成果与 macOS 主方向冲突点
- [ ] 在架构分析文档中标注既有成果与 macOS 主方向的冲突点与适配策略（如 Taskbar 已改造为 Dock 无冲突；Start Menu 需扩展为 Launcher 混合形态；窗口控件已改造为红黄绿无冲突）

### 1.5 Phase 1 验证（无代码变更）
- [ ] 确认 Phase 1 无任何代码变更，`python first/tools/fsos.py build` 构建状态不变；架构分析文档与 17 Phase 映射表就绪

---

## 2. Phase 2：Theme + Design Tokens（FSOS Design System 基础设施）

> 扩展 Theme API 至完整设计令牌体系，新增模糊分级 4 级 + 浅色主题 + FSOS Identity 令牌。
> 前置依赖：Phase 1。
> 改动文件：`first/user/theme_api.h` / `first/user/theme.c`。
> 关键决策：4 级模糊分级（裸机默认 Level 1 / LFB 默认 Level 2）+ 帧率监测自动降级（决策 4.3）。

### 2.1 theme_api.h 新增 blur_level_t 枚举与查询/设置声明
- [ ] 在 `first/user/theme_api.h` 新增 `blur_level_t` 枚举（`BLUR_LEVEL_0`/`BLUR_LEVEL_1`/`BLUR_LEVEL_2`/`BLUR_LEVEL_3`），新增 `theme_get_blur_level(void)` 与 `theme_set_blur_level(blur_level_t level)` 函数声明，`token_category_t` 枚举追加 `TOKEN_CATEGORY_BLUR_LEVEL`（追加在末尾，向后兼容）

### 2.2 theme_api.h 追加 FSOS Identity 颜色令牌
- [ ] 在 `first/user/theme_api.h` 的 `color_token_t` 枚举末尾追加 FSOS Identity 令牌（`COLOR_FSOS_ACCENT` / `COLOR_FSOS_LOGO` 等），保留既有 21 项颜色令牌不变（向后兼容）

### 2.3 theme.c 新增浅色主题色板
- [ ] 在 `first/user/theme.c` 新增 `light_colors_lfb[]` 与 `light_colors_8bpp[]` 浅色主题色板（各 21+ 项，浅色背景 + 深色文字 + 蓝色强调），保留既有 `dark_colors_lfb[]` / `dark_colors_8bpp[]` 深色主题不变

### 2.4 theme.c theme_get_color 按 g_mode 分支选择深/浅色板
- [ ] 在 `first/user/theme.c` 的 `theme_get_color` 与 `theme_get_color_idx` 中按 `g_mode`（`THEME_MODE_DARK`/`THEME_MODE_LIGHT`）分支选择对应色板，既有深色主题分支保留不变

### 2.5 theme.c 新增 g_blur_level 全局变量与默认值设置
- [ ] 在 `first/user/theme.c` 新增 `static blur_level_t g_blur_level` 全局变量，`theme_init` 中按宿主与显示模式设置默认值（裸机 `BLUR_LEVEL_1` / LFB `BLUR_LEVEL_2` / 8bpp `BLUR_LEVEL_0`）

### 2.6 theme.c theme_get_blur_radius 改按 g_blur_level 返回
- [ ] 在 `first/user/theme.c` 的 `theme_get_blur_radius` 中将原有"LFB 且 scale≥2 返回 8 否则 0"的二档逻辑改为按 `g_blur_level` 返回（`BLUR_LEVEL_0`→0 / `BLUR_LEVEL_1`→0 / `BLUR_LEVEL_2`→4 / `BLUR_LEVEL_3`→8）

### 2.7 theme.c 实现 theme_get_blur_level / theme_set_blur_level
- [ ] 在 `first/user/theme.c` 实现 `theme_get_blur_level`（返回 `g_blur_level`）与 `theme_set_blur_level`（设置 `g_blur_level` 后调用 `compositor_invalidate_all` 全屏重绘，需在 compositor.h 可用时引用，避免循环依赖则改为由调用方负责失效）

### 2.8 theme.c 校验明度层级单调
- [ ] 校验 `dark_colors_lfb[]` 满足 壁纸明度 < 面板 < 标题栏 < 聚焦/按下 单调递增（复用 modern_ui LUM_* 规范），若不满足则微调色值使层级清晰

### 2.9 Phase 2 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过无新增警告；运行既有单测确认全绿无回归

### 2.10 Phase 2 QEMU 功能验证
- [ ] 在 QEMU 中验证：`theme_get_blur_level` 返回正确分级（裸机默认 Level 1 / LFB 默认 Level 2）；浅色主题切换后视觉正确；深色主题默认呈现 macOS 风格（深蓝背景 + 蓝色强调 #4a9eff + 高对比浅文）；8bpp 降级为 Level 0 纯色

---

## 3. Phase 3：Font / Text 基础设施

> 提供统一字体接口 + Glyph Cache，确保中英混排正确与高性能。
> 前置依赖：Phase 2。
> 改动文件：新增 `first/user/font.h` / `first/user/font.c` / `first/user/glyph_cache.h` / `first/user/glyph_cache.c`；可能修复 `first/user/cjk.c`。
> 关键约束：复用 cjk_font.h 字形数据不重造，仅优化呈现与宽度计算。

### 3.1 新增 glyph_cache.h 声明 LRU 字形缓存接口
- [ ] 新增 `first/user/glyph_cache.h`，声明 `glyph_cache_get(uint32_t cp, int size, uint8_t fg)` / `glyph_cache_put(uint32_t cp, int size, uint8_t fg, const uint8_t* bitmap)` / `glyph_cache_clear(void)` 接口，定义 `GLYPH_CACHE_CAPACITY`（8bpp 256 / LFB 1024），容量按内存预算限定（8bpp ≤ 512KB / LFB ≤ 2MB）

### 3.2 新增 glyph_cache.c 实现 LRU 哈希表
- [ ] 新增 `first/user/glyph_cache.c`，实现哈希表（键 = `(codepoint << 16) | (size << 8) | fg`）+ LRU 链表，池预分配 `GLYPH_CACHE_CAPACITY` 条目，`glyph_cache_get` 返回位图指针或 NULL，`glyph_cache_put` 存入并 LRU 淘汰最旧，`glyph_cache_clear` 清空（主题/模式切换时调用）

### 3.3 新增 font.h 声明统一字体接口
- [ ] 新增 `first/user/font.h`，声明 `font_measure_text(const char* s)` / `font_draw_text(int x, int y, const char* s, uint8_t fg, uint8_t bg)` / `font_draw_text_over`（透明背景）/ `font_text_ellipsis` / `font_text_ellipsis_over` 接口

### 3.4 新增 font.c 实现统一字体接口（委托 cjk_* + Glyph Cache）
- [ ] 新增 `first/user/font.c`，`font_measure_text` 委托 `cjk_text_w`，`font_draw_text` 委托 `cjk_ui_text` 并集成 Glyph Cache（绘制前查询命中则直接 blit，未命中则绘制后存入），`font_draw_text_over` 委托 `cjk_ui_text_over`，`font_text_ellipsis*` 委托 `cjk_ui_text_ellipsis*`

### 3.5 修复 cjk.c 基础设施缺陷（如有）
- [ ] 检查 `first/user/cjk.c` 是否存在宽度计算/混排逻辑缺陷，若存在则优先修复基础设施（字形加载/宽度计算/UTF-8 解码），而非绕过；缺失字符以占位符 □ 替代不乱码崩溃

### 3.6 实现超长文本截断
- [ ] 在 `font_text_ellipsis` 中按 `font_measure_text` 测量宽度截断并追加 "…"，确保文本末尾显示省略号不溢出

### 3.7 Phase 3 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 3.8 Phase 3 QEMU 功能验证
- [ ] 在 QEMU 中验证：中英混排文本正确显示无乱码/缺失/截断；宽度计算准确（汉字 16px / ASCII 8px × g_sf）；Glyph Cache 命中率 >90%（重复绘制同一字形）；超长文本截断显示 "…"

---

## 4. Phase 4：Window Manager（含 Window Snap）

> 扩展窗口管理器，新增 Window Snap + 窗口状态机完善 + 应用回调异常隔离。
> 前置依赖：Phase 2（Theme blur_level）。
> 改动文件：`first/user/window.h` / `first/user/window.c` / `first/user/wm.c`；新增 `first/user/win_snap.h` / `first/user/win_snap.c`。
> 关键决策：独立 win_snap 模块 + app_t 新增 snap_region 字段向后兼容（决策 4.4）。

### 4.1 window.h 新增 snap_region_t 枚举与 app_t.snap_region 字段
- [ ] 在 `first/user/window.h` 新增 `snap_region_t` 枚举（`SNAP_NONE`/`SNAP_LEFT_HALF`/`SNAP_RIGHT_HALF`/`SNAP_TOP_HALF`/`SNAP_QUARTER_TL`/`SNAP_QUARTER_TR`/`SNAP_QUARTER_BL`/`SNAP_QUARTER_BR`），在 `app_t` 结构体末尾新增 `snap_region snap_region` 字段（默认 `SNAP_NONE`，既有应用不修改即可运行，向后兼容）

### 4.2 新增 win_snap.h 声明 Snap 接口
- [ ] 新增 `first/user/win_snap.h`，声明 `win_snap_on_drag(app_t* a, int mx, int my)` / `win_snap_preview_draw(int region)` / `win_snap_commit(app_t* a, int region)` / `win_snap_restore(app_t* a)` 接口

### 4.3 新增 win_snap.c 实现 Snap 触发检测
- [ ] 新增 `first/user/win_snap.c`，实现 `win_snap_on_drag`：检测鼠标进入边缘触发区（左/右边缘 8px → 半屏；顶部 8px → 最大化；四角 16px → 四分之一屏），返回对应 `snap_region_t`，未触发返回 `SNAP_NONE`

### 4.4 win_snap.c 实现 Snap 预览绘制
- [ ] 在 `first/user/win_snap.c` 实现 `win_snap_preview_draw`：按 region 计算预览几何 + 半透明 accent 色填充（alpha=120，颜色取 `theme_get_color(COLOR_ACCENT)`）+ 调用 `compositor_invalidate` 标记预览区脏

### 4.5 win_snap.c 实现 Snap 提交与还原
- [ ] 在 `first/user/win_snap.c` 实现 `win_snap_commit`（保存原几何至 `a->ox/oy/ow/oh`，按 region 设置新几何，`a->snap_region = region`，调用 `compositor_invalidate_all`）与 `win_snap_restore`（还原原几何，`a->snap_region = SNAP_NONE`）

### 4.6 wm.c 主循环拖动段插入 Snap 检测
- [ ] 在 `first/user/wm.c` 主循环的窗口拖动处理段插入 `win_snap_on_drag` 调用，触发时调用 `win_snap_preview_draw` 绘制预览；松手时若有 Snap 区域则 `win_snap_commit`，否则正常拖动结束；Snap 状态窗口拖动标题栏时先 `win_snap_restore` 再跟随鼠标（与最大化拖动还原一致）

### 4.7 window.c wm_constrain 在 Snap 状态下跳过钳制
- [ ] 在 `first/user/window.c` 的 `wm_constrain` 中新增判断：`a->snap_region != SNAP_NONE` 时跳过边界钳制（Snap 几何已合法），既有非 Snap 窗口钳制逻辑不变

### 4.8 wm.c 应用回调异常隔离
- [ ] 在 `first/user/wm.c` 主循环包裹 `a->draw` / `a->on_key` / `a->on_mouse` / `a->on_tick` / `a->on_rmouse` 调用，异常时标记 `a->open=0` 并关闭该窗口，不影响其他窗口与桌面（复用 `safe_callback.h` 机制）

### 4.9 wm.c 窗口数量上限提示
- [ ] 在 `first/user/wm.c` 的 `wm_launch_app` 中新增检查：打开窗口数超过 `NAPP=10` 时拒绝创建新窗口，弹出提示用户关闭已有窗口

### 4.10 window.c 轻量透明/模糊标题栏
- [ ] 在 `first/user/window.c` 的 `wm_draw_window` 标题栏绘制段新增：LFB 且 `theme_get_blur_level() >= BLUR_LEVEL_2` 时，标题栏经 `compositor_snapshot_backdrop` + 模糊 + 半透明叠加；性能不足或 8bpp 降级为纯色（复用 gui_macos_style 既有亚克力逻辑）

### 4.11 Phase 4 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 4.12 Phase 4 QEMU 功能验证
- [ ] 在 QEMU 中验证：拖动窗口至左/右边缘触发半屏预览 + 松手贴靠；至顶部触发最大化预览 + 松手最大化；至四角触发四分之一屏预览 + 松手贴靠；Snap 状态拖动标题栏先还原原几何再跟随鼠标；应用回调异常时该窗口关闭桌面其他正常；窗口数量超 10 时提示

---

## 5. Phase 5：Compositor / Dirty Region

> 扩展合成器，集成 Surface Cache + 动画脏区域合并 + 帧率监测驱动模糊分级自动降级。
> 前置依赖：Phase 2（blur_level）/ Phase 4（Snap 预览脏区）。
> 改动文件：`first/user/compositor.c` / `first/user/compositor.h`；新增 `first/user/surface_cache.h` / `first/user/surface_cache.c`。
> 关键决策：Surface Cache 仅 LFB 启用（8bpp 不启用节省内存）（决策 4.8）。

### 5.1 新增 surface_cache.h 声明静态表面缓存接口
- [ ] 新增 `first/user/surface_cache.h`，声明 `surface_cache_get(int id, const rect_t* geom)` / `surface_cache_put(int id, const rect_t* geom, const uint8_t* bitmap, int size)` / `surface_cache_invalidate(int id)` 接口，定义 `SURFACE_CACHE_CAPACITY`（LFB 16 / 8bpp 0 不启用），容量 ≤ 4MB

### 5.2 新增 surface_cache.c 实现 LRU 哈希表
- [ ] 新增 `first/user/surface_cache.c`，实现哈希表（键 = `(id << 16) | geom_hash`）+ LRU 链表，池预分配 `SURFACE_CACHE_CAPACITY` 条目；8bpp 路径下 `surface_cache_get` 恒返回 NULL（不启用）；窗口移动/缩放/内容变化时调用 `surface_cache_invalidate` 失效

### 5.3 compositor.c 集成 Surface Cache
- [ ] 在 `first/user/compositor.c` 的 `compositor_compose` 中合成静态窗口前查询 Surface Cache，命中则直接 blit，未命中则合成后存入；既有合成逻辑保留，Surface Cache 作为加速层

### 5.4 compositor.c 动画脏区域合并
- [ ] 在 `first/user/compositor.c` 中将动画推进产生的脏区域经 `compositor_invalidate` 合并入帧脏集合；动画结束时（`anim_tick` 返回 0）该区域不再标记脏，避免 CPU 占用

### 5.5 compositor.c 帧率监测驱动模糊分级自动降级
- [ ] 在 `first/user/compositor.c` 新增 `g_frame_count` / `g_fps_sample_start` 全局变量，每秒统计帧率；帧率 <25 FPS 持续 2 秒时自动 `theme_set_blur_level(current - 1)` 降级；帧率 >40 FPS 持续 5 秒时自动 `theme_set_blur_level(current + 1)` 升级（滞后避免抖动）

### 5.6 compositor.c 脏区域过大退化
- [ ] 在 `first/user/compositor.c` 的 `compositor_merge` 中新增检查：脏区域集合覆盖超过屏幕 70% 时退化为全屏重绘（调用 `compositor_invalidate_all`，更高效）

### 5.7 Phase 5 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 5.8 Phase 5 QEMU 功能与性能验证
- [ ] 在 QEMU 中验证：单窗口内容变化仅重绘该窗口区域及遮挡恢复区；光标移动仅重绘光标新旧位置覆盖区；Surface Cache 命中静态窗口（LFB 路径）；动画结束停止标记脏；帧率 <25 FPS 时模糊分级自动降级；无闪烁撕裂；LFB 帧率 ≥ 30 FPS

---

## 6. Phase 6：Desktop Shell

> 复用 gui_macos_style 已交付的顶栏/图标/壁纸/右键菜单，扩展状态指示与右键菜单统一控件。
> 前置依赖：Phase 2 / Phase 5。
> 改动文件：`first/user/shell.c`。
> 关键约束：desktop_topbar_h 返回值联动 wm_layout_init/wm_inval_motion/wm_toggle_maximize，不可随意变更。

### 6.1 shell.c 顶栏状态指示扩展
- [ ] 在 `first/user/shell.c` 的 `desktop_draw_topbar` 右侧扩展网络/音量/电池状态指示（从右向左排列），低分辨率（<480px）时仅显示时钟不显示状态指示，避免与左侧 FSOS 标志重叠

### 6.2 shell.c 右键菜单统一控件
- [ ] 在 `first/user/shell.c` 的 `desktop_draw_context_menu` 改用 `control.h` 的 `CTRL_CONTEXTMENU` 控件，视觉与其他右键菜单一致；`desktop_ctx_hit` / `desktop_ctx_execute` 同步适配统一控件

### 6.3 shell.c 刷新桌面全屏重绘
- [ ] 在 `first/user/shell.c` 的 `desktop_ctx_execute` 中确认"刷新桌面"项调用 `compositor_invalidate_all` 全屏重绘一次

### 6.4 shell.c 选中与启动分离
- [ ] 在 `first/user/shell.c` 的 `desktop_draw_icons` 中确认首次单击选中图标（`g_icons[i].selected=1`），再次双击启动；点击桌面空白处清除所有选中状态

### 6.5 shell.c 壁纸加载失败回退
- [ ] 在 `first/user/shell.c` 的 `desktop_draw_wallpaper` 中新增壁纸资源缺失/损坏检测，失败时回退至纯色背景（`theme_get_color(COLOR_BG)`），不崩溃

### 6.6 Phase 6 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 6.7 Phase 6 QEMU 功能验证
- [ ] 在 QEMU 中验证：顶栏贴顶全宽半透明 + 左侧 FSOS/菜单名 + 右侧时钟/状态指示；桌面图标右侧起排网格（复用 gui_macos_style）；右键桌面空白弹出统一风格上下文菜单；点击刷新桌面全屏重绘；单击图标选中、双击启动、点空白清除选中

---

## 7. Phase 7：Dock / Taskbar Hybrid

> 复用 gui_macos_style 已交付的 Dock，扩展相邻图标连带放大与配置化固定应用。
> 前置依赖：Phase 2 / Phase 5 / Phase 6。
> 改动文件：`first/user/taskbar.c`。
> 关键决策：Dock 居中悬浮叠加于最大化窗口之上（决策 4.1）。

### 7.1 taskbar.c 相邻图标连带放大
- [ ] 在 `first/user/taskbar.c` 的 `dock_magnify` 放大效果中扩展相邻图标连带渐变放大：按距离悬停图标的索引差衰减放大倍数（`magnify = base × (1 + (factor-1) × decay^|i-hover|)`，decay=0.5），鼠标移出时恢复原尺寸

### 7.2 taskbar.c 配置化固定应用
- [ ] 在 `first/user/taskbar.c` 中将固定应用列表从硬编码 `pinned[]={6,5,8,4,3}` 改为读取配置文件（`~/.fsos/dock.conf`），配置文件缺失时回退默认列表，不阻断启动

### 7.3 taskbar.c Dock 点击行为（macOS 三态）
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_hit_action` 中确认 Dock 点击行为：单击未打开应用启动；已打开未聚焦聚焦该窗口；已打开已聚焦最小化该窗口（macOS 行为）

### 7.4 taskbar.c 超屏宽自动缩小
- [ ] 在 `first/user/taskbar.c` 的 `geometry()` 中确认图标总数超屏宽 90% 时自动缩小图标尺寸与间距，图标尺寸下限 16px，Dock 仍居中完整可见

### 7.5 taskbar.c 8bpp 降级
- [ ] 在 `first/user/taskbar.c` 的 `taskbar_draw` 中确认 8bpp 模式 Dock 背景降级为深色实色（`COLOR_BG_TASKBAR`），保留圆角与阴影，布局与交互不变

### 7.6 Phase 7 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 7.7 Phase 7 QEMU 功能验证
- [ ] 在 QEMU 中验证：Dock 居中悬浮 + 半透明圆角 + 底部阴影；鼠标悬停图标及相邻图标连带放大（≥1.3 倍）；运行应用图标下方显示圆点指示；单击未打开启动/未聚焦聚焦/已聚焦最小化；超屏宽自动缩小；8bpp 降级深色实色

---

## 8. Phase 8：Launcher / Search（Spotlight + Launchpad + Start 混合）

> 新增 Launcher 模块，集成 Spotlight 搜索 + Launchpad 全屏网格 + Start 开始菜单三种形态。
> 前置依赖：Phase 2 / Phase 5 / Phase 9（Animation，可同步推进）。
> 改动文件：新增 `first/user/launcher.h` / `first/user/launcher.c`；`first/user/event_queue.h` / `first/user/event_queue.c` / `first/user/wm.c` / `first/user/startmenu.c`。
> 关键决策：三种形态经 launcher_mode_t 切换，Start 形态复用 startmenu.c 子模块（决策 4.2）。

### 8.1 新增 launcher.h 声明 Launcher 接口与枚举
- [ ] 新增 `first/user/launcher.h`，声明 `launcher_mode_t` 枚举（`LAUNCHER_SPOTLIGHT`/`LAUNCHER_LAUNCHPAD`/`LAUNCHER_START`）、`launcher_open(launcher_mode_t mode)` / `launcher_close()` / `launcher_is_open()` / `launcher_get_mode()` / `launcher_draw(int mx, int my)` / `launcher_on_key(int key)` / `launcher_on_click(int mx, int my)` / `launcher_on_mouse_move(int mx, int my)` 接口

### 8.2 新增 launcher.c 实现 Spotlight 形态
- [ ] 新增 `first/user/launcher.c`，实现 Spotlight 形态：屏幕中央上半部绘制搜索框（圆角半透明 + accent 边框，复用 `CTRL_TEXTBOX`），输入实时过滤应用/文件/命令并按 relevance 排序显示前 8 项（复用 `CTRL_LISTBOX`），键盘上下选择 / Enter 启动 / Esc 关闭 / Tab 切换类别

### 8.3 launcher.c 实现 Launchpad 形态
- [ ] 在 `first/user/launcher.c` 实现 Launchpad 形态：全屏半透明背景 + 应用图标网格（按 NAPP 排列，每行 6 列高分辨率 / 4 列低分辨率），翻页/滚动（鼠标滚轮 / 方向键），单击启动 / Esc 关闭

### 8.4 launcher.c 实现 Start 形态（复用 startmenu 子模块）
- [ ] 在 `first/user/launcher.c` 实现 Start 形态：复用 `startmenu.c` 子模块作为基础，扩展搜索区（顶部 TextBox）+ 固定应用区 + 推荐/最近文件区 + 用户区 + 电源区，半透明圆角深色背景 + 圆角分区

### 8.5 launcher.c 实现展开/收起动画
- [ ] 在 `first/user/launcher.c` 的 `launcher_open` / `launcher_close` 中调用 `anim_create(ANIM_LAUNCHER_OPEN/CLOSE, 200)` 启动缩放 + 淡入动画；动画关闭设置时即时展开/收起无动画

### 8.6 launcher.c 实现键盘导航与点击外部收起
- [ ] 在 `first/user/launcher.c` 的 `launcher_on_key` 实现完整键盘导航（方向键移动焦点 / Enter 启动 / Esc 收起 / Tab 切换区）；`launcher_on_click` 检测点击不在 Launcher 矩形时收起

### 8.7 launcher.c 电源操作显式触发
- [ ] 在 `first/user/launcher.c` 的 Start 形态电源区确认关机/重启/睡眠显式点击触发，禁止误触（与桌面右键菜单电源操作一致）

### 8.8 event_queue.h/c 新增 PRIO_LAUNCHER 优先级
- [ ] 在 `first/user/event_queue.h` 的 `event_priority_t` 枚举中追加 `PRIO_LAUNCHER`（介于 `PRIO_CTX_MENU` 与 `PRIO_START_MENU` 之间）；在 `first/user/event_queue.c` 的 `event_queue_dispatch` 中扩展 `PRIO_LAUNCHER` 分发逻辑，注册 `launcher_on_event` 处理器

### 8.9 wm.c 主循环集成 Launcher 事件分发
- [ ] 在 `first/user/wm.c` 主循环中集成 Launcher：Launcher 展开时拦截窗口/Dock 事件（Launcher 消费后停止冒泡），`launcher_draw` 在窗口循环之后绘制（悬浮于窗口之上）

### 8.10 startmenu.c 微调接口作为 Launcher 子模块
- [ ] 在 `first/user/startmenu.c` 中微调接口使其可作为 Launcher Start 形态子模块（可能需暴露内部绘制/命中函数），既有 Start 独立调用路径保留不变

### 8.11 Phase 8 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 8.12 Phase 8 QEMU 功能验证
- [ ] 在 QEMU 中验证：按搜索快捷键唤起 Spotlight 搜索框 + 实时过滤 + 键盘导航；按 Launchpad 快捷键唤起全屏应用网格 + 单击启动；从 Dock/顶栏入口唤起 Start 分区菜单；展开/收起播放动画；点击外部收起；电源显式触发

---

## 9. Phase 9：Animation System

> 扩展动画系统，新增 Launcher/Dock/Snap 动画类型 + reduced 模式 + 池容量评估。
> 前置依赖：Phase 2。
> 改动文件：`first/user/animation.h` / `first/user/animation.c`。
> 关键决策：ANIM_POOL_SIZE 从 16 提升至 24（决策 4.7）。

### 9.1 animation.h 追加 4 种动画类型
- [ ] 在 `first/user/animation.h` 的 `anim_type_t` 枚举末尾追加 `ANIM_LAUNCHER_OPEN` / `ANIM_LAUNCHER_CLOSE` / `ANIM_DOCK_MAGNIFY` / `ANIM_SNAP_PREVIEW`，既有 8 项不变（向后兼容）

### 9.2 animation.h 池容量提升至 24
- [ ] 在 `first/user/animation.h` 将 `ANIM_POOL_SIZE` 从 16 改为 24（评估 Launcher 展开 1 + Dock 多图标放大 5 + Snap 预览 1 + 窗口动画 4 + Hover/ButtonPress 多同时活跃），内存开销可控（24×40=960B）

### 9.3 animation.h/c 新增 anim_set_reduced / anim_get_reduced
- [ ] 在 `first/user/animation.h` 声明 `anim_set_reduced(int reduced)` / `anim_get_reduced()`；在 `first/user/animation.c` 新增 `static int g_reduced` 全局变量并实现两个函数

### 9.4 animation.c reduced 模式实现
- [ ] 在 `first/user/animation.c` 的 `anim_create` 中新增：`g_reduced=1` 时时长缩半（`duration /= 2`），效果简化；`g_reduced=0` 时恢复正常时长

### 9.5 animation.c 动画结束停止标记脏
- [ ] 在 `first/user/animation.c` 的 `anim_tick` 中确认动画完成时清除标记，该区域不再因动画标记脏，避免 CPU 占用；动画推进合并入脏帧判定

### 9.6 animation.c 8bpp 降级简单动画
- [ ] 在 `first/user/animation.c` 中新增 8bpp 路径降级：复杂动画降级为简单动画（淡入淡出/位移），不为视觉牺牲性能

### 9.7 animation.c 动画中断处理
- [ ] 在 `first/user/animation.c` 的 `anim_cancel` 中确认动画播放中目标元素销毁时立即终止动画，清除标记，无残留绘制

### 9.8 Phase 9 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 9.9 Phase 9 QEMU 功能验证
- [ ] 在 QEMU 中验证：Launcher 展开/收起、Dock 放大、Snap 预览动画播放；动画时长 100~250ms；reduced 模式时长缩半；动画结束停止标记脏 CPU 不占用；8bpp 降级简单动画；池容量足够不返回 ANIM_INVALID

---

## 10. Phase 10：Control System

> 补齐 TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 控件实现，确保统一视觉与键盘可达。
> 前置依赖：Phase 2 / Phase 3（Font）。
> 改动文件：`first/user/control.h` / `first/user/control.c` / `first/user/gui.c`；新增 `first/user/legacy_compat.h` / `first/user/legacy_compat.c`。
> 关键决策：旧 gui.h API 经 Legacy Compat Layer 委托至新 Control System（决策 4.6）。

### 10.1 control.c 补齐 CTRL_TEXTAREA 实现
- [ ] 在 `first/user/control.c` 的 `control_draw` / `control_on_mouse` / `control_on_key` 中补齐 `CTRL_TEXTAREA` 分支：多行文本编辑，光标移动/选择/复制粘贴，复用 `font_draw_text`，按 Theme 令牌绘制

### 10.2 control.c 补齐 CTRL_TREEVIEW 实现
- [ ] 在 `first/user/control.c` 补齐 `CTRL_TREEVIEW` 分支：树形列表，展开/折叠，缩进绘制，复用 `depths` 字段，按 Theme 令牌绘制

### 10.3 control.c 补齐 CTRL_SCROLLBAR 实现
- [ ] 在 `first/user/control.c` 补齐 `CTRL_SCROLLBAR` 分支：滚动条，拖动/点击上下箭头/点击轨道，按 Theme 令牌绘制

### 10.4 control.c 补齐 CTRL_MENU / CTRL_CONTEXTMENU 实现
- [ ] 在 `first/user/control.c` 补齐 `CTRL_MENU` / `CTRL_CONTEXTMENU` 分支：菜单项列表，悬停高亮，子菜单展开，按 Theme 令牌绘制

### 10.5 control.c 补齐 CTRL_DIALOG 实现
- [ ] 在 `first/user/control.c` 补齐 `CTRL_DIALOG` 分支：模态对话框，标题 + 内容 + 按钮（确定/取消），遮罩背景，按 Theme 令牌绘制

### 10.6 control.c 统一状态机与键盘可达
- [ ] 在 `first/user/control.c` 确认所有控件具备 NORMAL/HOVER/PRESSED/FOCUSED/DISABLED 五态，各态视觉由 Theme 令牌驱动；Tab/Shift+Tab 移动焦点 / Enter/Space 激活 / Esc 取消，复用 `focus_manager_*`

### 10.7 control.c 禁用态处理
- [ ] 在 `first/user/control.c` 确认 DISABLED 状态控件不响应任何交互，呈现降低对比的禁用视觉

### 10.8 新增 legacy_compat.h / legacy_compat.c
- [ ] 新增 `first/user/legacy_compat.h` / `first/user/legacy_compat.c`，将旧 gui.h API（`gui_title_bar` / `gui_button` / `gui_textbox` / `gui_dialog_*`）委托至新 Control System + Theme API，旧应用不修改即可运行

### 10.9 gui.c 改造委托至 control.h
- [ ] 在 `first/user/gui.c` 中将 `gui_button` / `gui_textbox` / `gui_dialog_*` 等改为委托至 `control.h`（经 `legacy_compat`），旧 API 语义不变仅视觉统一

### 10.10 Phase 10 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 10.11 Phase 10 QEMU 功能验证
- [ ] 在 QEMU 中验证：TextArea/TreeView/ScrollBar/Menu/ContextMenu/Dialog 控件绘制/事件正确；统一视觉 macOS 风格；键盘可达（Tab/Enter/Esc）；禁用态不响应；旧 gui.h API 应用经兼容层正常运行

---

## 11. Phase 11：File Manager（Finder + Explorer 混合）

> 改造文件管理器，采用 Sidebar/Toolbar/Breadcrumb/Content/StatusBar/ContextMenu/Dialog 统一布局。
> 前置依赖：Phase 2 / Phase 3 / Phase 10（Control）。
> 改动文件：`first/user/filemgr.c` / `first/user/filemgr.h`。
> 关键约束：浏览/打开/新建/删除/改名/磁盘信息业务功能保持不变，仅统一视觉与交互。

### 11.1 filemgr.c 实现 Sidebar 侧边栏区
- [ ] 在 `first/user/filemgr.c` 新增左侧 Sidebar 区：收藏/位置/设备树，复用 `CTRL_TREEVIEW`，按 Theme 令牌绘制

### 11.2 filemgr.c 实现 Toolbar 工具栏区
- [ ] 在 `first/user/filemgr.c` 新增顶部 Toolbar 区：后退/前进/上级/新建/删除/视图切换按钮，复用 `CTRL_BUTTON` + `CTRL_ICONBUTTON`

### 11.3 filemgr.c 实现 Breadcrumb 面包屑路径区
- [ ] 在 `first/user/filemgr.c` 新增 Breadcrumb 区：当前路径面包屑，复用 `CTRL_LABEL` + 分隔符

### 11.4 filemgr.c 实现 Content 区与视图切换
- [ ] 在 `first/user/filemgr.c` 改造 Content 区：文件网格（`CTRL_LISTBOX` 图标视图）/ 列表（`CTRL_LISTBOX` 详细视图），视图切换记忆用户偏好（写入 `~/.fsos/filemgr.conf`）

### 11.5 filemgr.c 实现 StatusBar 状态栏区
- [ ] 在 `first/user/filemgr.c` 新增底部 StatusBar 区：选中数/容量，复用 `CTRL_LABEL`

### 11.6 filemgr.c 右键菜单统一控件
- [ ] 在 `first/user/filemgr.c` 的右键菜单改用 `CTRL_CONTEXTMENU`，视觉与其他右键菜单一致

### 11.7 filemgr.c 错误对话框统一
- [ ] 在 `first/user/filemgr.c` 的文件操作失败（权限/文件系统错误）时弹出统一风格错误对话框（`CTRL_DIALOG`），可重试或取消

### 11.8 filemgr.c 移除旧视觉硬编码
- [ ] 审查 `first/user/filemgr.c` 移除旧视觉硬编码颜色/控件样式，均经 Theme API / Control System 获取

### 11.9 Phase 11 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 11.10 Phase 11 QEMU 功能验证
- [ ] 在 QEMU 中验证：文件管理器可见 Sidebar/Toolbar/Breadcrumb/Content/StatusBar 统一布局；使用统一控件视觉一致；浏览/打开/新建/删除/改名功能不变；右键菜单统一风格；图标/列表视图切换并记忆偏好；错误对话框统一风格

---

## 12. Phase 12：Editor

> 改造编辑器，新增多 Tab + Modified Indicator + UTF-8 + Undo/Redo。
> 前置依赖：Phase 2 / Phase 3 / Phase 10。
> 改动文件：`first/user/editor.c` / `first/user/editor.h`。
> 关键约束：编辑/语法高亮/文件读写业务功能保持不变。

### 12.1 editor.c 实现 TabBar 多 Tab 标签栏
- [ ] 在 `first/user/editor.c` 新增顶部 TabBar：复用 `CTRL_TAB`，每 Tab 对应一个文件独立缓冲区，显示文件名 + Modified Indicator（●）

### 12.2 editor.c 实现 Modified Indicator
- [ ] 在 `first/user/editor.c` 中未保存修改的文件 Tab 显示 ● 标记，保存后标记消失

### 12.3 editor.c 实现 UTF-8 编码读写
- [ ] 在 `first/user/editor.c` 中以 UTF-8 编码读写文件，正确显示中文内容（复用 `font_draw_text`）；非 UTF-8 文件尝试自动检测编码或提示用户选择编码

### 12.4 editor.c 实现 Undo/Redo
- [ ] 在 `first/user/editor.c` 新增撤销栈 + 重做栈，Ctrl+Z 撤销 / Ctrl+Y 或 Ctrl+Shift+Z 重做

### 12.5 editor.c 实现保存与另存为
- [ ] 在 `first/user/editor.c` 实现 Ctrl+S 保存 / Ctrl+Shift+S 另存为，保存后 Modified Indicator 消失；保存失败（磁盘满/权限不足）时弹出统一错误对话框，Modified Indicator 保留

### 12.6 editor.c 统一布局（LineNumber + EditorArea + StatusBar）
- [ ] 在 `first/user/editor.c` 改造为统一布局：左侧行号（复用 `font_draw_text`）+ 编辑区（复用 `CTRL_TEXTAREA`，语法高亮保留）+ 底部状态栏（光标位置/编码/修改指示，复用 `CTRL_LABEL`）

### 12.7 Phase 12 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 12.8 Phase 12 QEMU 功能验证
- [ ] 在 QEMU 中验证：打开多文件多 Tab 显示 + 未保存文件 Tab 显示 ●；UTF-8 中文文件正确显示与保存无乱码；Ctrl+Z 撤销 / Ctrl+Y 重做正确；Ctrl+S 保存后标记消失；编辑/语法高亮功能不变

---

## 13. Phase 13：Terminal

> 改造终端，新增多 Tab + 统一布局。
> 前置依赖：Phase 2 / Phase 3 / Phase 10。
> 改动文件：`first/user/terminal.c` / `first/user/terminal.h`。
> 关键约束：命令执行/shell 交互/Python REPL 业务功能保持不变。

### 13.1 terminal.c 实现 TabBar 多 Tab 标签栏
- [ ] 在 `first/user/terminal.c` 新增顶部 TabBar：复用 `CTRL_TAB`，每 Tab 独立 shell 会话

### 13.2 terminal.c 实现多 shell 会话
- [ ] 在 `first/user/terminal.c` 中新建 Tab 启动独立 shell 会话，关闭 Tab 终止对应 shell

### 13.3 terminal.c 统一布局（TerminalOutput + Prompt + StatusBar）
- [ ] 在 `first/user/terminal.c` 改造为统一布局：输出区（复用 `font_draw_text`，保留既有滚动/历史）+ 提示符（复用 `font_draw_text`）+ 底部状态栏（当前路径/退出码，复用 `CTRL_LABEL`）

### 13.4 terminal.c shell 异常退出处理
- [ ] 在 `first/user/terminal.c` 中 shell 进程异常退出时状态栏显示退出码，Tab 保留可关闭

### 13.5 Phase 13 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 13.6 Phase 13 QEMU 功能验证
- [ ] 在 QEMU 中验证：新建终端 Tab 启动独立 shell 会话；统一布局视觉一致；命令执行/shell 交互/Python REPL 功能不变；shell 异常退出显示退出码 Tab 保留可关闭

---

## 14. Phase 14：DevStudio / Task Manager / Settings

> 改造 DevStudio/TaskMgr/Settings，统一视觉与控件，Settings 采用 macOS System Settings 风格。
> 前置依赖：Phase 2 / Phase 3 / Phase 10。
> 改动文件：`first/user/devstudio.c` / `first/user/taskmgr.c`；新增或改造 `first/user/settings.c` / `first/user/settings.h`。
> 关键约束：DevStudio/TaskMgr/Settings 业务功能保持不变，仅统一视觉。

### 14.1 devstudio.c 统一控件改造
- [ ] 在 `first/user/devstudio.c` 改造使用 `control.h` 控件 + Theme 令牌，视觉与桌面一致，移除旧视觉硬编码

### 14.2 taskmgr.c 统一控件改造
- [ ] 在 `first/user/taskmgr.c` 改造进程列表/资源占用使用 `CTRL_LISTBOX` + Theme 令牌，视觉统一，移除旧视觉硬编码

### 14.3 新增 settings.h / settings.c 实现 Sidebar + Content 布局
- [ ] 新增 `first/user/settings.h` / `first/user/settings.c`，采用 macOS System Settings 风格：Sidebar（侧边栏分类：外观/显示器/声音/网络/用户/应用/系统，复用 `CTRL_TREEVIEW`）+ Content（设置内容，复用 `CTRL_PANEL` + 各类控件）

### 14.4 settings.c 实现设置项
- [ ] 在 `first/user/settings.c` 实现设置项：主题模式（深/浅，调用 `theme_set_mode`）/ 模糊分级（0-3，调用 `theme_set_blur_level`）/ 动画开关（调用 `anim_set_enabled`）/ 降低动画（调用 `anim_set_reduced`）/ Dock 固定应用 / 视图偏好

### 14.5 settings.c 实现持久化
- [ ] 在 `first/user/settings.c` 中设置写入 `~/.fsos/settings.conf`，启动时读取应用

### 14.6 Phase 14 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 14.7 Phase 14 QEMU 功能验证
- [ ] 在 QEMU 中验证：DevStudio/TaskMgr 视觉统一使用统一控件；Settings 呈 Sidebar+Content macOS 风格布局；设置项可配置（主题/模糊/动画）且持久化（重启后保留）；DevStudio/TaskMgr/Settings 业务功能不变

---

## 15. Phase 15：Platform Abstraction Layer

> 新增 platform/ 目录，集中收敛平台差异（Path API + Platform API + Permission API）。
> 前置依赖：Phase 1-14（业务模块完成，可开始收敛 #ifdef）。
> 改动文件：新增 `first/platform/` 目录（7 个文件）；业务模块散落 #ifdef 收敛至 PAL。
> 关键决策：三层 API + 四宿主桥接，FSOS 裸机使用内核原生实现（决策 4.5）。

### 15.1 新增 first/platform/ 目录与 path.h / path.c
- [ ] 新增 `first/platform/path.h` / `first/platform/path.c`，实现 Path API：`path_join(dst, dst_size, a, b)` / `path_normalize` / `path_get_home` / `path_get_temp` / `path_get_separator` / `path_is_absolute`，按宿主选择分隔符（Win `\` / 其他 `/`），消解 `.` 与 `..`

### 15.2 新增 platform.h / platform.c
- [ ] 新增 `first/platform/platform.h` / `first/platform/platform.c`，实现 Platform API：`platform_open_file` / `platform_save_file` / `platform_launch_process` / `platform_clipboard_get` / `platform_clipboard_set` / `platform_notify` / `platform_get_env`，按宿主桥接原生能力

### 15.3 新增 permission.h / permission.c
- [ ] 新增 `first/platform/permission.h` / `first/platform/permission.c`，实现 Permission API：`permission_request(permission_type_t type)` / `permission_check`，屏蔽 Win UAC / macOS Sandbox / Linux sudo / FSOS 直接授予差异

### 15.4 新增 host_platform_t 枚举与 host_get_platform
- [ ] 在 `first/platform/platform.h` 新增 `host_platform_t` 枚举（`HOST_FSOS`/`HOST_WINDOWS`/`HOST_MACOS`/`HOST_LINUX`）与 `host_get_platform()` 声明；实现按 `host_platform.py` / `detect_host.cmake` 探测结果返回当前宿主

### 15.5 新增 host_fsos.c 裸机原生实现
- [ ] 新增 `first/platform/host_fsos.c`，提供 FSOS 裸机原生实现（直接内核调用），不依赖宿主操作系统

### 15.6 新增 host_win.c Windows 桥接
- [ ] 新增 `first/platform/host_win.c`，桥接 Windows 原生能力（`ShellExecute` / `OpenClipboard` / UAC `ShellExecute "runas"`）

### 15.7 新增 host_mac.c macOS 桥接
- [ ] 新增 `first/platform/host_mac.c`，桥接 macOS 原生能力（`open` / `NSPasteboard` / Sandbox `AuthorizationCopyRights`）

### 15.8 新增 host_linux.c Linux 桥接
- [ ] 新增 `first/platform/host_linux.c`，桥接 Linux 原生能力（`xdg-open` / `xclip` / `pkexec` sudo）

### 15.9 业务模块散落 #ifdef 收敛至 PAL
- [ ] 扫描业务模块散落的 `#ifdef _WIN32` / `#ifdef __APPLE__` / `#ifdef __linux__`，迁移至 `first/platform/` 对应 `host_*.c` 实现，业务代码改为经 PAL 调用

### 15.10 PAL 宿主能力不可用与权限拒绝处理
- [ ] 在 PAL 各 `host_*.c` 中实现宿主能力不可用时返回不支持错误码或回退至内置实现不崩溃；权限请求被拒绝时中止操作返回权限拒绝错误

### 15.11 Phase 15 构建配置扩展
- [ ] 在 `first/tools/` 构建配置中新增 PAL 构建配置：按宿主选择 PAL 实现源文件（`host_win.c` / `host_mac.c` / `host_linux.c` / `host_fsos.c`），构建命令不变仅扩展配置

### 15.12 Phase 15 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 15.13 Phase 15 QEMU 功能验证
- [ ] 在 QEMU 中验证：业务模块不出现散落 #ifdef；Path API 跨平台正确（FSOS 裸机使用 `/` 分隔符）；Platform API 桥接宿主原生；Permission API 显式提权；FSOS 裸机使用原生实现不依赖宿主

---

## 16. Phase 16：Windows / macOS / Linux Host Compatibility

> FSOS 工具/应用在 Win/macOS/Linux 宿主运行，构建产物等价，Command Key Mapping。
> 前置依赖：Phase 15（PAL）。
> 改动文件：`first/user/event_queue.c` / `first/user/event_queue.h`；`first/tools/` 构建配置扩展。
> 关键决策：event_queue 层映射 Command Key，应用代码统一使用映射后键值（决策 4.9）。

### 16.1 event_queue.h/c 新增 event_map_command_key
- [ ] 在 `first/user/event_queue.h` 声明 `event_map_command_key(int key)`；在 `first/user/event_queue.c` 实现按 `host_get_platform()` 返回 Cmd（macOS 宿主）/ Ctrl（Win/Linux/FSOS），应用快捷键（Ctrl+C/V/X/Z/S/A 等）经此统一

### 16.2 应用快捷键改用 event_map_command_key
- [ ] 将应用快捷键（编辑器 Ctrl+Z/Y/S、终端 Ctrl+C、文件管理器等）改用 `event_map_command_key(KEY_C)` 等映射后键值，macOS 下自动变为 Cmd+C/V/X/Z/S/A

### 16.3 构建产物等价验证
- [ ] 在 Windows / macOS / Linux 三平台分别执行 `python first/tools/fsos.py build`，确认产出的可引导镜像功能等价，启动哨兵 `FSOS_BOOT_OK` 均出现（复用 cross_platform 特性）

### 16.4 GUI 应用宿主运行验证
- [ ] 验证 FSOS GUI 应用（文件管理器/编辑器/终端等）在宿主平台运行时经 PAL 使用宿主原生窗口/输入/剪贴板能力，或回退至内置渲染

### 16.5 宿主能力缺失回退处理
- [ ] 验证宿主平台缺少某项能力（如 Linux 无 UAC）时 PAL 回退至该平台最接近能力或禁用该功能，不崩溃

### 16.6 裸机优先保护
- [ ] 验证宿主兼容代码经 PAL 隔离，裸机路径不引入宿主依赖，性能与稳定性不受影响

### 16.7 Phase 16 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 16.8 Phase 16 跨平台功能验证
- [ ] 在 macOS 宿主验证 Command 键映射为 Cmd；在 Windows/Linux/FSOS 验证映射为 Ctrl；三平台构建产物均可引导且启动哨兵出现

---

## 17. Phase 17：Installer / Updater / Uninstaller

> 完整跨平台安装/更新/卸载系统，含版本检查/下载/校验/备份/回滚/进度。
> 前置依赖：Phase 15（PAL）/ Phase 16（Host Compat）。
> 改动文件：`first/user/installer.c` / `first/user/installer.h`；新增 `first/user/updater.h` / `first/user/updater.c` / `first/user/uninstaller.h` / `first/user/uninstaller.c`。
> 关键决策：9 阶段更新状态机，每步失败可回滚（决策 4.10）。

### 17.1 installer.c 扩展四平台安装向导
- [ ] 在 `first/user/installer.c` 复用既有图形安装向导，扩展至四平台（Windows MSI / macOS DMG / Linux AppImage / FSOS ISO），保留 weak symbol 机制不破坏两遍链接

### 17.2 新增 updater.h 声明更新器接口
- [ ] 新增 `first/user/updater.h`，声明 `update_stage_t` 枚举（`STAGE_CHECK`/`STAGE_DOWNLOAD`/`STAGE_VERIFY`/`STAGE_BACKUP`/`STAGE_INSTALL`/`STAGE_VERIFY_INSTALL`/`STAGE_ROLLBACK`/`STAGE_DONE`/`STAGE_FAILED`）、`updater_check_version` / `updater_download` / `updater_verify` / `updater_backup` / `updater_install` / `updater_rollback` / `updater_run` 接口

### 17.3 新增 updater.c 实现版本检查
- [ ] 新增 `first/user/updater.c`，实现 `updater_check_version(current, &latest)`：复用网络栈或宿主能力查询最新版本，返回 1=有新版本 / 0=已是最新 / -1=检查失败

### 17.4 updater.c 实现下载与校验
- [ ] 在 `first/user/updater.c` 实现 `updater_download(url, dst, progress_cb)`（下载至临时目录，支持断点续传/取消，进度回调）与 `updater_verify(path, signature)`（校验签名/哈希，失败拒绝安装 + 删除已下载包）

### 17.5 updater.c 实现备份与回滚
- [ ] 在 `first/user/updater.c` 实现 `updater_backup(backup_path)`（复制当前版本至备份目录）与 `updater_rollback(backup_path)`（失败时恢复备份版本）

### 17.6 updater.c 实现完整流程状态机
- [ ] 在 `first/user/updater.c` 实现 `updater_run(url, signature)`：按 `update_stage_t` 状态机编排完整流程（check → download → verify → backup → install → verify_install），任一步失败回滚；回滚失败时提示严重错误 + 引导手动恢复（使用安装介质）

### 17.7 新增 uninstaller.h / uninstaller.c
- [ ] 新增 `first/user/uninstaller.h` / `first/user/uninstaller.c`，实现 `uninstaller_run(complete)`（complete=1 清理所有含用户配置 / complete=0 保留用户文档/配置）与 `uninstaller_complete()`（完全卸载清理所有相关文件）

### 17.8 更新/卸载权限提升集成
- [ ] 在 `first/user/updater.c` / `first/user/uninstaller.c` 中进入 install/uninstall 阶段前经 `permission_request(PERM_INSTALL/PERM_UNINSTALL)` 显式请求权限提升，用户确认后执行

### 17.9 更新/卸载进度反馈与取消
- [ ] 在 `first/user/updater.c` / `first/user/uninstaller.c` 中下载/安装/卸载显示进度条（`CTRL_PROGRESSBAR`）+ 取消按钮，支持用户取消

### 17.10 Phase 17 编译与单测验证
- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过；运行既有单测确认全绿无回归

### 17.11 Phase 17 跨平台功能验证
- [ ] 在各平台运行安装器验证完成安装系统可启动；版本检查正确对比；下载 + 校验失败拒绝安装；备份 + 回滚正确（更新失败自动回滚至备份版本系统可正常启动）；卸载保留用户文档/配置；权限显式请求；进度反馈 + 可取消

---

## 18. 全量集成验证与回归测试

> 确保 17 Phase 全部完成后整体功能可用且无回归。
> 前置依赖：Phase 1-17 全部完成。

### 18.1 17 Phase 全量编译验证
- [ ] 执行 `python first/tools/fsos.py build` 确认全量编译通过，无新增编译错误/警告

### 18.2 既有单测全绿验证
- [ ] 运行既有全部单测，确认全绿无回归（ui_polish / modern_ui / hires / gui_framework / gui_macos_style / gui_visual_align / cross_platform 已交付能力全部保持）

### 18.3 QEMU 启动哨兵验证
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 确认 QEMU 启动成功，启动哨兵 `FSOS_BOOT_OK` 出现

### 18.4 8bpp + LFB 双路径验证
- [ ] 在 QEMU/VMware 中分别以 8bpp mode13h（320x200 调色板）与 LFB 32bpp（≥1920x1080 真彩）路径启动，验证界面布局/交互语义一致，视觉差异仅限能力降级项（8bpp 无真抗锯齿/真模糊）

### 18.5 分辨率与高 DPI 自适应验证
- [ ] 在 320x200 / 1024x768 / 1920x1080 三档分辨率与 UI Scale 1.0/1.25/1.5/2.0 下启动，验证圆角/间距/字体按缩放因子合理缩放，元素不重叠/不越界/不丢失

### 18.6 内存占用验证
- [ ] 验证 GUI 总内存占用 8bpp ≤ 2MB / LFB ≤ 8MB（含双缓冲 + 窗口 + 主题 + 控件池 + 动画 + Glyph Cache + Surface Cache）

### 18.7 帧率与性能验证
- [ ] 在 LFB 路径下含动画交互场景验证帧率 ≥ 30 FPS；空闲无交互时跳帧零绘制 CPU 不被 GUI 占用；动画结束停止重绘；鼠标移动到光标更新端到端延迟 ≤ 1 帧（≤33ms）；按键到视觉反馈延迟 ≤ 2 帧（≤66ms）

### 18.8 跨平台构建产物等价验证
- [ ] 在 Windows / macOS / Linux 三平台分别构建，确认产出的可引导镜像功能等价，启动哨兵 `FSOS_BOOT_OK` 均出现

### 18.9 10 个应用功能不回归验证
- [ ] 逐个打开 10 个应用（关于/用户/时钟/设置/开发/编辑器/文件管理器/磁盘工具/任务管理器/终端），执行打开→操作（拖拽/键盘/点击控件）→关闭流程，验证行为与升级前一致

### 18.10 设计方向达成验证
- [ ] 验证 70% macOS + 20% Windows 11 + 10% FSOS Identity 视觉风格可观察：顶部全局菜单栏 + 底部居中悬浮 Dock + 窗口左上角红黄绿控件 + 亚克力半透明 + 圆角柔和阴影 + 蓝色强调 + 极简层级 + FSOS 标志独立身份

---

## 19. 代码审查与变更确认

> 确保交付质量与改造范围可控。
> 前置依赖：任务组 18（全量集成验证通过）。

### 19.1 snake_case 命名审查
- [ ] 审查全部新增 C 函数命名（`dock_magnify` / `launcher_open` / `win_snap_on_drag` / `path_join` / `platform_open_file` / `updater_check_version` / `uninstaller_run` 等）符合 snake_case 规范，无驼峰/下划线混用

### 19.2 Theme API 令牌复用审查
- [ ] 审查新增绘制代码中颜色/圆角/间距/模糊均经 `theme_get_color` / `theme_get_radius` / `theme_get_padding` / `theme_get_metric` / `theme_get_blur_level` 获取，无硬编码魔法数（圆角半径 6、间距 8、alpha 220、模糊强度等均改为令牌或常量）

### 19.3 零签名变更确认
- [ ] 确认既有公开接口签名不变（`wm_draw_window` / `wm_hit_test` / `taskbar_draw` / `desktop_draw_topbar` / `theme_get_color` 等），仅函数体内实现扩展；`app_t` 回调契约（draw/on_key/on_mouse/on_tick/on_rmouse）签名不变

### 19.4 枚举追加向后兼容确认
- [ ] 确认所有新增枚举项（`blur_level_t` / `snap_region_t` / `launcher_mode_t` / `update_stage_t` / `host_platform_t` / `anim_type_t` 追加项 / `event_priority_t` 追加项 / `color_token_t` 追加项）均追加在末尾，既有值不变

### 19.5 改造范围与不改动文件确认
- [ ] 确认改动仅限 design.md §5.1 改动文件清单所列文件；不改动文件清单（cjk.* / icon.* / sidebar.* / pinyin.* / vm.* / vscode.* / disktool.* / lang.* / module.* / safe_callback.* / aurora_wallpaper*.h / desktop.cpp / app.c / first/kernel/ / first/boot/）未被修改

### 19.6 新增模块清单确认
- [ ] 确认新增模块均为独立可删除：font.h/c / glyph_cache.h/c / win_snap.h/c / surface_cache.h/c / launcher.h/c / legacy_compat.h/c / settings.h/c / updater.h/c / uninstaller.h/c / first/platform/（path/platform/permission/host_fsos/host_win/host_mac/host_linux），回滚时直接删除不影响既有功能

### 19.7 设计与实现一致性核对（10 项关键决策）
- [ ] 核对 design.md §4 关键架构决策在代码中均已落实：
  - 决策 4.1 Dock 居中悬浮叠加于最大化窗口之上
  - 决策 4.2 Launcher 三形态经 launcher_mode_t 切换 + Start 复用 startmenu
  - 决策 4.3 模糊分级 4 级 + 帧率监测自动降级
  - 决策 4.4 独立 win_snap 模块 + app_t.snap_region 向后兼容
  - 决策 4.5 platform/ 三层 API + 四宿主桥接
  - 决策 4.6 legacy_compat 旧 gui.h 委托新 Control System
  - 决策 4.7 ANIM_POOL_SIZE 16→24
  - 决策 4.8 Surface Cache 仅 LFB 启用
  - 决策 4.9 event_map_command_key 按 host 映射 Cmd/Ctrl
  - 决策 4.10 更新器 9 阶段状态机 + 每步可回滚

### 19.8 DFX 约束满足确认
- [ ] 确认 DFX 约束全满足：性能（≥30 FPS / 局部重绘 / 内存达标 / 动画不耗 CPU / 响应延迟达标 / 裸机默认 BlurLevel ≤1 / 缓存命中）/ 可靠性（不崩溃 / 无闪烁 / 降级一致 / 异常恢复 / 更新回滚）/ 安全性（电源防误触 / 权限显式 / 更新包校验）/ 可维护性（视觉参数集中 / 控件复用 / 平台差异集中 / snake_case / 分阶段可验证 / 回归保护）/ 兼容性（不破坏既有子系统 / 旧 GUI API 兼容 / 既有特性复用 / 显示模式兼容 / 构建流程不变 / 跨平台产物等价）

### 19.9 回滚策略确认
- [ ] 确认每 Phase 改动独立提交可 `git revert` 回滚；新增模块可删除；既有文件扩展可还原；枚举追加可还原；app_t.snap_region 字段可还原；高风险改动（wm.c 主循环 Snap/Launcher 集成）可经配置开关灰度启用失败时关闭回退
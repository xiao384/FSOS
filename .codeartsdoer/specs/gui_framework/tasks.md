# FSOS GUI Framework 全面升级 — 编码任务规划（Feature: gui_framework）

> **任务规划依据**：
> - 需求规格：`.codeartsdoer/specs/gui_framework/spec.md`（858 行）
> - 技术设计：`.codeartsdoer/specs/gui_framework/design.md`（1440 行，含 Phase 1-10 分阶段优先级、22 条 wm.c 拆分映射表、8 类接口签名、10 项风险缓解、13 个集成点）
>
> **任务规划原则**：
> 1. **垂直切割**：按 Phase 2-10 业务功能分组，每阶段独立可验证
> 2. **可验收**：每个任务验收标准 = 编译通过 + 41 单测全绿 + QEMU 视觉验证
> 3. **原子性**：单任务变更文件 ≤ 5 个，单次编码会话可完成验证
> 4. **有序性**：任务按依赖关系排序，被依赖者在前，可拓扑排序执行
> 5. **契约保护**：所有任务不得破坏 app_t 回调契约（draw/on_key/on_mouse/on_tick/on_rmouse）
>
> **统一验证命令**（所有任务完成后执行）：
> - 构建：`python first/tools/fsos.py build`
> - 验证：`python first/tools/fsos.py verify --timeout 25 --no-gdb`
>
> **关键约束**：
> - C 语言，CLion IDE，snake_case 函数命名
> - 不破坏 app_t 回调契约；裸机性能优先（Dirty Region/动画不阻塞）
> - 每完成一个 Phase 必须编译 + 41 单测回归 + QEMU 视觉检查
> - PowerShell 5.1 的 -Clean 标志会触发 Remove-Item bug，需手动清理目录（`Remove-Item -Recurse -Force build\` 单独执行）
> - theme.h 宏从常量变为函数调用后，不能在数组大小/switch-case 等需要常量表达式的场景使用（THEME_SCALE/THEME_SF 保留编译期常量）

---

## 1. Phase 2：统一 Theme API（运行时设计令牌表）

**写作指导**：本阶段建立运行时 Theme API，替代 theme.h 编译期宏，是后续所有阶段的视觉基础。核心风险是宏→函数调用导致编译错误，需排查所有使用点。

### 1.1 T2.1 创建 theme_api.h 头文件（令牌枚举与查询接口声明）

- [ ] 在 `first/user/theme_api.h` 新增令牌类别枚举 `token_category_t`（COLOR/FONT/FONT_SIZE/RADIUS/BORDER/SHADOW/PADDING/MARGIN/ANIM_DURATION/ICON_SIZE）
- [ ] 新增主题模式枚举 `theme_mode_t`（THEME_MODE_DARK/THEME_MODE_LIGHT）
- [ ] 新增颜色令牌 ID 枚举 `color_token_t`（COLOR_BG..COLOR_COUNT，共 21 项，覆盖背景/前景/强调/边框/阴影/任务栏/菜单/状态色）
- [ ] 新增字体令牌 ID 枚举 `font_token_t`（FONT_CJK/ASCII/TITLE/BODY/SMALL）
- [ ] 新增圆角令牌 ID 枚举 `radius_token_t`（RADIUS_WINDOW_T/PANEL_T/CTRL_T/MENU_T）
- [ ] 声明查询接口：`theme_init`、`theme_get_color`、`theme_get_font_w/h`、`theme_get_radius`、`theme_get_padding`、`theme_get_shadow`、`theme_get_anim_duration`、`theme_get_accent`、`theme_set_mode`、`theme_get_mode`、`theme_get_color_idx`
- **变更文件**：`first/user/theme_api.h`（新增）
- **依赖任务**：无（Phase 1 分析已完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：低（纯头文件声明）

### 1.2 T2.2 实现 theme.c 运行时令牌表（深色/浅色 + LFB/8bpp 降级）

- [ ] 在 `first/user/theme.c` 新增深色主题 LFB 令牌表 `dark_colors_lfb[COLOR_COUNT]`（0xRRGGBB 真彩，含 21 项：深蓝黑背景 0x0A1929 / 蓝色强调 0x2B88D8 / 高对比浅色文字 0xE8F0FC 等，见 design.md 2.6.2）
- [ ] 新增深色主题 8bpp 降级令牌表 `dark_colors_8bpp[COLOR_COUNT]`（调色板索引，复用 COL_WALL_F/COL_UI_TITLE_SOFT/COL_ACCENT/COL_UI_BG_SOFT 等既有色板）
- [ ] 新增浅色主题令牌表 `light_colors_lfb` / `light_colors_8bpp`（备用，默认不激活）
- [ ] 实现内部静态状态：`g_theme_mode`、`g_is_lfb`、`g_scale`
- [ ] 实现 `theme_init(int is_lfb, int scale)`：按显示模式初始化，默认深色主题
- [ ] 实现 `theme_get_color(color_token_t id)`：返回当前主题对应 0xRRGGBB（LFB）或调色板索引（8bpp 经 theme_get_color_idx）
- [ ] 实现 `theme_get_radius/padding/shadow/anim_duration`：按 scale 缩放返回（复用 THEME_SF 机制）
- [ ] 实现 `theme_set_mode/theme_get_mode`：主题切换（切换后标记全屏脏，由 compositor 处理）
- **变更文件**：`first/user/theme.c`（新增）、`first/user/theme_api.h`（若需补充内部类型）
- **依赖任务**：T2.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测（新文件独立编译）
- **预估复杂度**：中（令牌表数据量大但逻辑简单）

### 1.3 T2.3 theme.h 宏委托至 Theme API（兼容层）

- [ ] 修改 `first/user/theme.h`：顶部 `#include "theme_api.h"`
- [ ] 将 `RADIUS_WINDOW/PANEL/CTRL` 宏改为委托：`#define RADIUS_WINDOW (theme_get_radius(RADIUS_WINDOW_T))` 等
- [ ] 将 `GRID_UNIT/SM/MD/LG` 宏改为委托：`#define GRID_SM (theme_get_padding(0))` 等
- [ ] 将 `SHADOW_OFF/COL/FOCUS/NORM` 宏改为委托至 `theme_get_shadow`/`theme_get_color_idx`
- [ ] 保留 `THEME_SCALE`/`THEME_SF` 为编译期常量（依赖 `gfx_font_scale()` 但可缓存，因数组大小/switch-case 需要）
- [ ] 排查所有 theme.h 宏使用点（wm.c/gui.c/icon.c 等），确认无在数组大小/switch-case 等需要常量表达式场景误用
- **变更文件**：`first/user/theme.h`（修改）
- **依赖任务**：T2.2
- **兼容性约束**：不触及 app_t 契约；**修改 theme.h 宏**（从常量变为函数调用）；可能影响 41 单测（需回归）
- **预估复杂度**：中（需排查所有使用点，风险中等）

### 1.4 T2.4 Theme API 初始化接入与分辨率自适应

- [ ] 在 `wm.c` 的 `wm_layout_init`（wm.c:1036-1059）中调用 `theme_init(gfx_is_lfb(), gfx_font_scale())`
- [ ] 验证 8bpp mode13h（320x200）与 LFB 32bpp（≥1920x1080）两条路径下令牌值正确缩放
- [ ] 验证明度层级单调：壁纸明度 < 面板 < 标题栏 < 聚焦/按下（spec 5.1.1.5）
- [ ] 验证降级一致：8bpp 与 LFB 布局/交互语义一致，仅视觉效果按能力降级
- **变更文件**：`first/user/wm.c`（修改初始化调用）
- **依赖任务**：T2.3
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：低

### 1.5 T2.5 Phase 2 验证（编译 + 41 单测 + QEMU 视觉一致）

- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 确认 41 单测全绿
- [ ] QEMU 启动桌面，确认视觉与升级前一致（兼容层生效，theme.h 宏委托至 Theme API 但返回值与原常量等价）
- [ ] 确认无回归：既有 8 个应用（关于/用户/时钟/设置/开发/编辑器/文件管理器/磁盘工具）视觉正常
- **变更文件**：无（验证任务）
- **依赖任务**：T2.4
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 2. Phase 3：Window Manager + Compositor（窗口管理器与脏区域合成）

**写作指导**：本阶段从 wm.c 拆分窗口管理/合成/事件队列/异常隔离，是 GUI Framework 的核心骨架。核心风险是 app_t 契约破坏与全局状态丢失同步。

### 2.1 T3.1 创建 compositor.h/compositor.c（脏区域管理 + 合成）

- [ ] 在 `first/user/compositor.h` 定义 `rect_t`（x,y,w,h）、`DIRTY_REGION_MAX=32`
- [ ] 声明接口：`compositor_init`、`compositor_invalidate`、`compositor_invalidate_all`、`compositor_has_dirty`、`compositor_get_regions`、`compositor_merge`、`compositor_clear`、`compositor_compose`、`compositor_flip`
- [ ] 在 `first/user/compositor.c` 实现脏区域列表（静态数组 `regions[32]` + `count`）
- [ ] 实现 Dirty Region 合并算法（按 x 排序，相邻间距 ≤ 20px 合并，O(n²) n≤32，见 design.md 2.4.1）
- [ ] 实现 `compositor_compose`：遍历脏区域，仅绘制区域内涉及的元素（壁纸/图标/窗口/任务栏/菜单/光标）
- [ ] 实现 `compositor_flip`：调用 `gfx_flip()` 翻页上屏
- [ ] 保守策略：首帧/全屏变化/刷新桌面强制 `compositor_invalidate_all`
- **变更文件**：`first/user/compositor.h`（新增）、`first/user/compositor.c`（新增）
- **依赖任务**：T2.5（Phase 2 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测（新文件独立）
- **预估复杂度**：中高（脏区域合并算法 + 合成遍历逻辑）

### 2.2 T3.2 创建 window.h/window.c（窗口状态机 + 生命周期）

- [ ] 在 `first/user/window.h` 定义 `win_state_t`（NORMAL/MINIMIZED/MAXIMIZED/FOCUSED/UNFOCUSED）、`hit_kind_t`（含 HT_RESIZE_L/R/T/B/TL/TR/BL/BR）、`window_t`（含 id/x/y/w/h/ox/oy/ow/oh/z/state/open/app）、`hit_result_t`
- [ ] 声明接口：`wm_create_window`、`wm_destroy_window`、`wm_focus_window`、`wm_move_window`、`wm_resize_window`、`wm_minimize_window`、`wm_maximize_window`、`wm_restore_window`、`wm_get_window`、`wm_get_focused`、`wm_get_workarea`、`wm_hit_test`、`wm_draw_window`、`wm_draw_all`、`wm_cycle_focus`
- [ ] 在 `first/user/window.c` 迁移 wm.c:52-69（app_t 定义保留签名）、wm.c:104-117（g_app[8] 初始化）、wm.c:121-138（g_focus/g_drag 等全局状态迁移为内部静态）
- [ ] 迁移 wm.c:521-630（win_btn_x/draw_window/round_rect_hit/win_hit）至 window.c，draw_window 内部查询 Theme API 替代硬编码
- [ ] 迁移 wm.c:635-656（launch/wm_launch_app）至 window.c
- [ ] 实现窗口状态机（见 design.md 2.1.3.1）：NORMAL↔FOCUSED↔MINIMIZED↔MAXIMIZED 合法流转，非法操作忽略
- [ ] 实现缩放手柄命中（HT_RESIZE_*）与最小尺寸钳制（MIN_WIN_W=120, MIN_WIN_H=80）
- **变更文件**：`first/user/window.h`（新增）、`first/user/window.c`（新增）、`first/user/wm.h`（若 app_t 迁移则保留兼容声明）
- **依赖任务**：T3.1
- **兼容性约束**：**触及 app_t 契约**（app_t 定义迁移至 window.h 但签名不变）；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：高（窗口状态机 + 命中测试 + 拖动/缩放逻辑）

### 2.3 T3.3 创建 event_queue.h/event_queue.c（事件缓冲 + 优先级分发）

- [ ] 在 `first/user/event_queue.h` 定义 `event_type_t`（MOUSE_MOVE/LEFT/RIGHT/DOUBLE_CLICK/SCROLL/KEY）、`gui_event_t`（type/x/y/key/pressed/timestamp）、`EVENT_QUEUE_SIZE=64`
- [ ] 声明接口：`event_queue_init`、`event_queue_push`、`event_queue_pop`、`event_queue_dispatch`、`event_queue_count`、`event_queue_poll_from_drivers`
- [ ] 在 `first/user/event_queue.c` 实现环形缓冲队列（events[64] + head/tail）
- [ ] 实现 `event_queue_poll_from_drivers`：从 kb_poll/mouse_poll 采集原始事件入队
- [ ] 实现优先级分发算法（见 design.md 2.4.3）：上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面
- [ ] 迁移 wm.c:661-750（hk_*/handle_hotkey）快捷键处理至 event_queue.c 或 input.c
- **变更文件**：`first/user/event_queue.h`（新增）、`first/user/event_queue.c`（新增）
- **依赖任务**：T3.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中（环形缓冲 + 分发逻辑）

### 2.4 T3.4 创建 safe_callback.h/safe_callback.c（回调异常隔离）

- [ ] 在 `first/user/safe_callback.h` 声明 `safe_callback_draw`、`safe_callback_on_key`、`safe_callback_on_mouse`、`safe_callback_on_tick`、`safe_callback_on_rmouse`
- [ ] 在 `first/user/safe_callback.c` 实现回调异常隔离算法（见 design.md 2.4.4）：setjmp/longjmp 包装，异常时标记窗口异常并关闭，标记脏区域
- [ ] 评估 FSOS 内核栈模型对 setjmp/longjmp 支持；若不支持，降级为返回值检查方案
- [ ] window.c 中所有 app_t 回调调用改为经 safe_callback 包装
- **变更文件**：`first/user/safe_callback.h`（新增）、`first/user/safe_callback.c`（新增）、`first/user/window.c`（修改回调调用点）
- **依赖任务**：T3.2
- **兼容性约束**：**触及 app_t 契约**（回调经包装层调用，但签名不变）；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：中（setjmp/longjmp 或降级方案）

### 2.5 T3.5 wm.c 主循环委托至新模块（兼容入口）

- [ ] 修改 `first/user/wm.c` 的 `wm_demo_run`（wm.c:1060-1317）：初始化新模块（theme_init/compositor_init/event_queue_init/anim_init）
- [ ] 主循环改为：`event_queue_poll_from_drivers` → `event_queue_dispatch` → `anim_tick` → `if(compositor_has_dirty){compositor_compose;compositor_flip;}` → `hlt`
- [ ] 迁移 wm.c:232-245（draw_cursor）至 compositor.c 或 input.c
- [ ] 迁移 wm.c:1036-1059（wm_layout_init）至各模块 init
- [ ] wm.c 保留为兼容入口，全局状态通过模块接口访问
- **变更文件**：`first/user/wm.c`（修改主循环）、`first/user/compositor.c`（若 draw_cursor 迁入）
- **依赖任务**：T3.4
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响 41 单测**（主循环重构需回归）
- **预估复杂度**：高（主循环重构，全局状态迁移）

### 2.6 T3.6 Phase 3 验证（编译 + 41 单测 + QEMU 窗口操作）

- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 确认 41 单测全绿
- [ ] QEMU 验证：窗口创建/销毁/拖动/缩放/最大化/最小化/还原/聚焦正常
- [ ] QEMU 验证：脏区域合成生效（单个窗口内容变化仅重绘该区域，光标移动仅重绘新旧位置）
- [ ] QEMU 验证：连续创建/销毁窗口 100 次无崩溃；快速拖动 10 秒无残留
- [ ] QEMU 验证：app_t 回调契约不变，既有 8 应用正常运行
- **变更文件**：无（验证任务）
- **依赖任务**：T3.5
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 3. Phase 4：Desktop Shell（桌面外壳）

**写作指导**：本阶段从 wm.c 拆分桌面壁纸/图标/右键菜单，是用户首先感知的层面。依赖 Phase 3 的 Compositor 与 Window Manager。

### 3.1 T4.1 创建 desktop.h/desktop.c 框架与壁纸绘制

- [ ] 在 `first/user/desktop.h` 声明 `desktop_init`、`desktop_draw_wallpaper`、`desktop_draw_icons`、`desktop_icon_hit`、`desktop_context_menu`、`desktop_refresh`
- [ ] 在 `first/user/desktop.c` 迁移 wm.c:930-967（draw_wallpaper）+ aurora_wallpaper.h 集成
- [ ] 壁纸默认深蓝/蓝黑色系，按屏幕尺寸缩放；壁纸加载失败回退纯色背景（theme_get_color(COLOR_BG)）
- [ ] 壁纸绘制经 compositor_invalidate 标记脏区域
- **变更文件**：`first/user/desktop.h`（新增）、`first/user/desktop.c`（新增）
- **依赖任务**：T3.6（Phase 3 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 3.2 T4.2 迁移桌面图标与选中/双击逻辑

- [ ] 迁移 wm.c:174-187（g_icons 桌面图标数据）+ wm.c:832-871（icon_x/icon_y/draw_icons/icon_hit）至 desktop.c
- [ ] 迁移 wm.c:139-149（g_ctx 上下文菜单数据）至 desktop.c
- [ ] 实现选中与启动分离：首次单击选中高亮，再次双击启动；点击桌面空白清除选中
- [ ] 桌面图标绘制经 compositor_invalidate 标记脏区域
- **变更文件**：`first/user/desktop.c`（修改）、`first/user/wm.c`（移除已迁移代码）
- **依赖任务**：T4.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：中

### 3.3 T4.3 迁移桌面右键菜单与电源操作

- [ ] 迁移 wm.c:983-1035（wm_poweroff/wm_reboot/ctx_hit/ctx_execute/draw_context_menu）至 desktop.c
- [ ] 迁移 wm.c:970-982（draw_tip）至 desktop.c
- [ ] 迁移 wm.c:751-779（draw_help_overlay）至 desktop.c
- [ ] 实现桌面右键菜单：右键空白弹出（打开终端/文件管理器/刷新/关于/关机/重启），右键窗口/任务栏不弹桌面菜单
- [ ] 实现"刷新桌面"全屏标记脏（compositor_invalidate_all）
- [ ] 电源操作经显式点击触发，禁止误触
- **变更文件**：`first/user/desktop.c`（修改）、`first/user/wm.c`（移除已迁移代码）
- **依赖任务**：T4.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：中

### 3.4 T4.4 Phase 4 验证（编译 + 41 单测 + QEMU 桌面）

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：壁纸显示深色系按屏缩放；桌面图标单击选中/双击启动/右键菜单正常
- [ ] QEMU 验证：刷新桌面全屏重绘；电源操作显式触发
- **变更文件**：无（验证任务）
- **依赖任务**：T4.3
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 4. Phase 5：Taskbar（任务栏居中布局）

**写作指导**：本阶段重构任务栏为 Windows 11 风格居中布局，含半透明/亚克力质感。依赖 Phase 3 的 Window Manager 与 Compositor。

### 4.1 T5.1 创建 taskbar.h/taskbar.c 框架与居中布局

- [ ] 在 `first/user/taskbar.h` 声明 `taskbar_init`、`taskbar_draw`、`taskbar_hit`、`taskbar_add_window`、`taskbar_remove_window`、`taskbar_update_focus`、`taskbar_get_rect`
- [ ] 在 `first/user/taskbar.c` 迁移 wm.c:872-925（draw_taskbar）+ wm.c:482-520（rtc_update）
- [ ] 重构为居中布局：[Start][Search][Running Apps]...[Net][Vol][Clock]，计算居中起始 x
- [ ] 任务栏区域经 compositor_invalidate 标记脏；wm_get_workarea 排除任务栏区域
- **变更文件**：`first/user/taskbar.h`（新增）、`first/user/taskbar.c`（新增）、`first/user/window.c`（wm_get_workarea 排除任务栏）
- **依赖任务**：T4.4（Phase 4 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：中

### 4.2 T5.2 实现运行中应用列表与焦点高亮

- [ ] 任务栏显示当前运行中应用图标/名称（从 WindowManager 查询窗口列表）
- [ ] 当前焦点应用高亮（theme_get_color(COLOR_TASKBAR_ACTIVE)）
- [ ] 点击任务栏应用图标切换窗口：已聚焦→最小化，最小化→还原并聚焦，非聚焦→聚焦
- [ ] 悬停高亮（theme_get_color(COLOR_TASKBAR_HOVER)），移出恢复常态
- **变更文件**：`first/user/taskbar.c`（修改）
- **依赖任务**：T5.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 4.3 T5.3 实现时钟与系统状态区

- [ ] RTC 驱动时钟显示 HH:MM，实时刷新（秒级或分钟级变化标记任务栏时钟区域脏）
- [ ] RTC 不可用时显示 "--:--" 或回退 tick 计时
- [ ] 系统状态区（网络/音量）占位，功能可后续填充
- [ ] 开始入口按钮，点击展开/收起开始菜单（与 startmenu.c 联动）
- **变更文件**：`first/user/taskbar.c`（修改）
- **依赖任务**：T5.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：低

### 4.4 T5.4 实现半透明/亚克力背景

- [ ] LFB 路径：任务栏背景使用 `gfx_alpha_over_rgb` 合成半透明/亚克力质感（theme_get_color(COLOR_TASKBAR_BG) + alpha）
- [ ] 8bpp 路径：降级为纯色（COL_UI_BG_SOFT 或 Theme API 降级值），布局不变
- [ ] 圆角任务栏（theme_get_radius(RADIUS_PANEL_T)），与桌面壁纸协调
- **变更文件**：`first/user/taskbar.c`（修改）
- **依赖任务**：T5.3
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 4.5 T5.5 Phase 5 验证（编译 + 41 单测 + QEMU 任务栏）

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：任务栏居中布局，结构 [Start][Search][Apps]...[Net][Vol][Clock]
- [ ] QEMU 验证：运行中应用高亮/点击切换/悬停高亮正常
- [ ] QEMU 验证：时钟实时刷新；LFB 半透明/8bpp 降级纯色
- **变更文件**：无（验证任务）
- **依赖任务**：T5.4
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 5. Phase 6：Start Menu（开始菜单分区布局）

**写作指导**：本阶段重构开始菜单为分区布局（搜索/固定应用/推荐/用户/电源），含搜索过滤与键盘导航。依赖 Phase 5 的 Taskbar。

### 5.1 T6.1 创建 startmenu.h/startmenu.c 框架与分区布局

- [ ] 在 `first/user/startmenu.h` 声明 `startmenu_init`、`startmenu_open`、`startmenu_close`、`startmenu_draw`、`startmenu_hit`、`startmenu_search`、`startmenu_is_open`
- [ ] 在 `first/user/startmenu.c` 迁移 wm.c:156-171（g_start 开始菜单数据）+ wm.c:780-831（sm_*/draw_start_menu）
- [ ] 重构为分区布局：搜索区域 / 固定应用区 / 推荐最近文件区 / 用户区域 / 电源区域
- [ ] 半透明深色圆角背景（theme_get_color(COLOR_MENU_BG) + RADIUS_MENU_T），与任务栏视觉协调
- **变更文件**：`first/user/startmenu.h`（新增）、`first/user/startmenu.c`（新增）、`first/user/wm.c`（移除已迁移代码）
- **依赖任务**：T5.5（Phase 5 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：中

### 5.2 T6.2 实现搜索过滤与固定应用启动

- [ ] 搜索框支持输入应用名/文件名过滤固定应用与推荐项，实时过滤
- [ ] 固定应用区显示常用应用图标，单击启动（启动后开始菜单收起）
- [ ] 推荐区显示最近打开文件（从文件系统获取），单击在对应应用中打开
- **变更文件**：`first/user/startmenu.c`（修改）
- **依赖任务**：T6.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 5.3 T6.3 实现用户区/电源区与键盘导航

- [ ] 用户区显示当前用户名/头像，点击展开用户操作（注销/切换用户）
- [ ] 电源区提供关机/重启/睡眠，显式点击触发，禁止误触
- [ ] 键盘导航：方向键移动焦点、Enter 启动、Esc 收起、Tab 切换区
- [ ] 点击菜单外区域收起（event_queue_dispatch 优先级处理）
- **变更文件**：`first/user/startmenu.c`（修改）
- **依赖任务**：T6.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 5.4 T6.4 Phase 6 验证（编译 + 41 单测 + QEMU 开始菜单）

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：开始菜单展开/收起/搜索/启动/键盘导航正常
- [ ] QEMU 验证：点击外部收起；电源操作显式触发
- **变更文件**：无（验证任务）
- **依赖任务**：T6.3
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 6. Phase 7：Animation System（动画系统）

**写作指导**：本阶段新增动画系统，管理短动画实例（100~250ms），不阻塞主循环。依赖 Phase 3 的 Compositor。可与 Phase 6 并行但需在 Phase 6 验证后接入开始菜单动画。

### 6.1 T7.1 创建 animation.h/animation.c（动画实例 + 插值）

- [ ] 在 `first/user/animation.h` 定义 `anim_type_t`（WINDOW_OPEN/CLOSE/MINIMIZE/RESTORE/STARTMENU_OPEN/CLOSE/HOVER/BUTTON_PRESS）、`anim_id_t`、`ANIM_DURATION_MIN=100`、`ANIM_DURATION_MAX=250`
- [ ] 声明接口：`anim_init`、`anim_create`、`anim_cancel`、`anim_tick`、`anim_is_active`、`anim_get_progress`、`anim_set_enabled`、`anim_get_enabled`
- [ ] 在 `first/user/animation.c` 实现动画实例池（animations[16] + enabled 标志）
- [ ] 实现插值算法（见 design.md 2.4.2）：线性 + 二次 ease-out 缓动，定点数（progress 0..1000）避免浮点
- [ ] 8bpp 降级：复杂动画（缩放+模糊）降级为淡入淡出（仅 alpha 插值）
- **变更文件**：`first/user/animation.h`（新增）、`first/user/animation.c`（新增）
- **依赖任务**：T3.6（Phase 3 完成，Compositor 可用）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 6.2 T7.2 动画接入开始菜单与窗口操作

- [ ] 开始菜单展开/收起注册动画（ANIM_STARTMENU_OPEN/CLOSE，100~250ms），动画期间菜单区域渐进显示/隐藏
- [ ] 窗口打开/关闭/最小化/还原注册动画（ANIM_WINDOW_*），动画期间窗口区域渐进变化
- [ ] `anim_tick` 每帧推进所有活跃动画进度，动画涉及区域经 compositor_invalidate 标记脏
- [ ] 动画结束后停止标记脏（该区域不再因动画标记脏）
- **变更文件**：`first/user/animation.c`（修改）、`first/user/startmenu.c`（接入动画）、`first/user/window.c`（接入动画）
- **依赖任务**：T7.1、T6.4（Phase 6 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响 41 单测
- **预估复杂度**：中

### 6.3 T7.3 动画全局开关与不阻塞主循环

- [ ] `anim_set_enabled(0)` 全局关闭所有动画，即时展开/收起无动画
- [ ] 动画推进在主循环内非阻塞调用（anim_tick 不等待动画完成，每帧仅推进进度）
- [ ] 动画不引入逐帧全屏重绘（仅动画涉及区域标记脏）
- [ ] 用户偏好（动画开关）复用既有 sysconf 机制存储
- **变更文件**：`first/user/animation.c`（修改）、`first/user/wm.c`（主循环 anim_tick 调用）
- **依赖任务**：T7.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：低

### 6.4 T7.4 Phase 7 验证（编译 + 41 单测 + QEMU 动画）

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：开始菜单展开/收起动画流畅不阻塞；窗口操作动画正常
- [ ] QEMU 验证：动画关闭后即时展开/收起；动画期间系统可交互
- [ ] QEMU 验证：动画结束后该区域不再重绘（空闲零绘制）
- **变更文件**：无（验证任务）
- **依赖任务**：T7.3
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 7. Phase 8：Control System（控件系统）

**写作指导**：本阶段新增统一控件系统（14 控件 × 5 态），gui.c 旧控件委托至新控件。依赖 Phase 2 的 Theme API 与 Phase 3 的 Compositor。

### 7.1 T8.1 创建 control.h/control.c 框架（控件类型 + 5 态状态机）

- [ ] 在 `first/user/control.h` 定义 `control_type_t`（14 种：BUTTON/LABEL/TEXTBOX/TEXTAREA/CHECKBOX/RADIOBUTTON/LIST/TREEVIEW/TAB/SCROLLBAR/MENU/CONTEXTMENU/DIALOG/PANEL）、`control_state_t`（NORMAL/HOVER/PRESSED/FOCUSED/DISABLED）、`control_t`
- [ ] 声明接口：`control_create`、`control_destroy`、`control_set_state`、`control_get_state`、`control_set_enabled`、`control_set_visible`、`control_handle_event`、`control_draw`、`control_hit_test`
- [ ] 在 `first/user/control.c` 实现控件状态机（见 design.md 2.1.3.2）：NORMAL↔HOVER↔PRESSED↔FOCUSED 流转，DISABLED 独立
- [ ] 视觉由 Theme API 令牌驱动（颜色/圆角/间距/字体），不硬编码
- **变更文件**：`first/user/control.h`（新增）、`first/user/control.c`（新增）
- **依赖任务**：T3.6（Phase 3 完成）、T2.5（Phase 2 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中高（状态机 + 事件处理框架）

### 7.2 T8.2 实现 Button/Label/Panel 基础控件

- [ ] 实现 Button：5 态视觉（常态/悬停/按下/聚焦/禁用），Enter/Space 激活，点击回调
- [ ] 实现 Label：文本显示，支持中英文混排（复用 cjk.c），对齐方式
- [ ] 实现 Panel：容器面板，圆角背景（theme_get_color(COLOR_BG_PANEL)），可嵌套子控件
- [ ] 每个控件绘制经 compositor_invalidate 标记脏
- **变更文件**：`first/user/control.c`（修改）
- **依赖任务**：T8.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 7.3 T8.3 实现 TextBox/TextArea/CheckBox/RadioButton 输入控件

- [ ] 实现 TextBox：单行输入，光标闪烁（on_tick 驱动），键盘输入/退格/方向键，焦点边框高亮
- [ ] 实现 TextArea：多行输入，滚动支持，光标移动
- [ ] 实现 CheckBox：勾选/未勾选两态，点击切换，Space 切换
- [ ] 实现 RadioButton：单选组，点击选中，方向键切换
- **变更文件**：`first/user/control.c`（修改）
- **依赖任务**：T8.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中高（文本输入与光标管理）

### 7.4 T8.4 实现 List/TreeView/Tab/ScrollBar 容器控件

- [ ] 实现 List：列表项，单击选中，双击激活，方向键导航
- [ ] 实现 TreeView：树形结构，展开/收起，缩进显示
- [ ] 实现 Tab：标签页组，点击切换，内容区联动
- [ ] 实现 ScrollBar：滚动条，拖动滑块/点击箭头/点击轨道，与 List/TextArea 联动
- **变更文件**：`first/user/control.c`（修改）
- **依赖任务**：T8.3
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中高（容器控件交互复杂）

### 7.5 T8.5 实现 Menu/ContextMenu/Dialog 弹出控件

- [ ] 实现 Menu：菜单项列表，悬停高亮，点击激活，子菜单展开
- [ ] 实现 ContextMenu：上下文菜单，右键触发，点击外部收起
- [ ] 实现 Dialog：对话框，模态/非模态，标题/内容/按钮区，ESC 关闭
- **变更文件**：`first/user/control.c`（修改）
- **依赖任务**：T8.4
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：中

### 7.6 T8.6 创建 focus_manager.c 与 gui.c 兼容委托

- [ ] 在 `first/user/focus_manager.h` 声明 `focus_manager_init`、`focus_manager_add`、`focus_manager_remove`、`focus_manager_next`、`focus_manager_prev`、`focus_manager_get_focused`
- [ ] 在 `first/user/focus_manager.c` 实现控件焦点链（Tab/Shift+Tab 焦点移动）与窗口焦点（Alt+Tab 循环切换 + 松开 Alt 确认）
- [ ] 修改 `first/user/gui.c`：gui_button/gui_textbox/gui_dialog_form 内部改为创建 control_t 并委托（compat_gui_init）
- [ ] gui.c 旧控件 API 签名保留，内部委托至新控件系统
- **变更文件**：`first/user/focus_manager.h`（新增）、`first/user/focus_manager.c`（新增）、`first/user/gui.c`（修改）
- **依赖任务**：T8.5
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响 41 单测**（gui.c 委托需回归）
- **预估复杂度**：中

### 7.7 T8.7 Phase 8 验证（编译 + 41 单测 + QEMU 控件）

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：控件 5 态视觉（常态/悬停/按下/聚焦/禁用）正确
- [ ] QEMU 验证：键盘可达（Tab/Shift+Tab/方向键/Enter/Space/Esc）正常
- [ ] QEMU 验证：gui.c 旧控件经委托后视觉统一、功能不变
- **变更文件**：无（验证任务）
- **依赖任务**：T8.6
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 8. Phase 9：File Manager 改造

**写作指导**：本阶段改造文件管理器使用 Control System 控件 + Theme API，是首个应用改造范例。依赖 Phase 8 的 Control System。

### 8.1 T9.1 filemgr.c 接入 Theme API 与 Control System

- [ ] 修改 `first/user/filemgr.c`：替换硬编码颜色/圆角/间距为 Theme API 查询（theme_get_color/theme_get_radius/theme_get_padding）
- [ ] 替换旧控件（gui_button/gui_textbox 等）为 Control System 控件（control_create + control_draw）
- [ ] 文件列表使用 List 控件，路径输入使用 TextBox 控件，操作按钮使用 Button 控件
- [ ] 保持文件管理器业务逻辑不变（文件读写/目录遍历/快捷键语义）
- **变更文件**：`first/user/filemgr.c`（修改）
- **依赖任务**：T8.7（Phase 8 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响 41 单测**（应用改造需回归）
- **预估复杂度**：中

### 8.2 T9.2 Phase 9 验证（编译 + 41 单测 + QEMU 文件管理器）

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：文件管理器视觉统一（深色主题/圆角/统一控件），功能不变（文件浏览/打开/编辑/快捷键）
- **变更文件**：无（验证任务）
- **依赖任务**：T9.1
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 9. Phase 10：Editor / Terminal / DevStudio / TaskMgr 改造

**写作指导**：本阶段改造剩余应用使用 Control System + Theme API，完成全面视觉统一。依赖 Phase 8 的 Control System 与 Phase 9 的验证模式。

### 9.1 T10.1 editor.c 改造（接入 Theme API + Control System）

- [ ] 修改 `first/user/editor.c`：替换硬编码视觉参数为 Theme API 查询
- [ ] 编辑器菜单/按钮使用 Control System 控件，文本区使用 TextArea 控件
- [ ] 保持编辑器业务逻辑不变（文件打开/编辑/保存/快捷键）
- **变更文件**：`first/user/editor.c`（修改）
- **依赖任务**：T9.2（Phase 9 验证模式确立）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响 41 单测**
- **预估复杂度**：中

### 9.2 T10.2 terminal.c 改造（接入 Theme API + Control System）

- [ ] 修改 `first/user/terminal.c`：替换硬编码视觉参数为 Theme API 查询
- [ ] 终端输入/输出区使用 TextArea 控件，命令提示使用 Label 控件
- [ ] 保持终端业务逻辑不变（命令执行/历史/快捷键）
- **变更文件**：`first/user/terminal.c`（修改）
- **依赖任务**：T10.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响 41 单测**
- **预估复杂度**：中

### 9.3 T10.3 devstudio.c 与 taskmgr.c 改造

- [ ] 修改 `first/user/devstudio.c`：替换硬编码视觉参数为 Theme API 查询，控件使用 Control System
- [ ] 修改 `first/user/taskmgr.c`：替换硬编码视觉参数为 Theme API 查询，进程列表使用 List 控件
- [ ] 保持各应用业务逻辑不变
- **变更文件**：`first/user/devstudio.c`（修改）、`first/user/taskmgr.c`（修改）
- **依赖任务**：T10.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响 41 单测**
- **预估复杂度**：中

### 9.4 T10.4 Phase 10 验证与全量回归

- [ ] 执行构建与验证命令，确认编译通过 + 41 单测全绿
- [ ] QEMU 验证：所有应用视觉统一（深色主题/圆角/统一控件/统一间距）
- [ ] QEMU 验证：所有应用功能不变（编辑器/终端/DevStudio/任务管理器业务逻辑）
- [ ] 全量回归：既有 41 单测全绿，既有功能无回归
- **变更文件**：无（验证任务）
- **依赖任务**：T10.3
- **兼容性约束**：全量回归检查
- **预估复杂度**：低

---

## 10. 部署与配置

### 10.1 T11.1 构建配置与清理脚本

- [ ] 确认 `python first/tools/fsos.py build` 构建命令正常工作（spec 4.5.5）
- [ ] 确认 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 验证命令正常工作
- [ ] 文档化 PowerShell 5.1 的 -Clean 标志 Remove-Item bug 规避：手动执行 `Remove-Item -Recurse -Force build\` 而非 -Clean
- [ ] 确认 CLion IDE 项目配置（CMakeLists.txt/compile_commands.json）包含新增源文件（theme.c/compositor.c/window.c/desktop.c/taskbar.c/startmenu.c/animation.c/control.c/event_queue.c/focus_manager.c/safe_callback.c）
- **变更文件**：`CMakeLists.txt` 或等效构建配置（修改）
- **依赖任务**：T10.4
- **兼容性约束**：不影响功能逻辑
- **预估复杂度**：低

### 10.2 T11.2 用户偏好持久化配置

- [ ] 主题模式（深色/浅色）切换经 sysconf 机制持久化
- [ ] 动画开关经 sysconf 机制持久化
- [ ] 用户偏好在系统重启后恢复
- **变更文件**：`first/user/theme.c`（修改，接入 sysconf）、`first/user/animation.c`（修改，接入 sysconf）
- **依赖任务**：T11.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；不影响 41 单测
- **预估复杂度**：低

---

## 11. 审查与最终验证

### 11.1 T12.1 代码审查与设计一致性核对

- [ ] 审查所有新增模块（theme/compositor/window/desktop/taskbar/startmenu/animation/control/event_queue/focus_manager/safe_callback）代码风格一致性（snake_case、头文件保护、静态内部状态）
- [ ] 核对 design.md 接口签名与实现一致性（8 类接口、22 条 wm.c 拆分映射、13 个集成点）
- [ ] 核对 app_t 回调契约保持不变（draw/on_key/on_mouse/on_tick/on_rmouse 签名与调用语义）
- [ ] 核对代码中无硬编码视觉参数（颜色/圆角/间距字面量均经 Theme API 引用，spec 5.1.1.6）
- [ ] 核对控件复用（新应用使用 Control System，不自行实现基础控件，spec 4.4.2）
- **变更文件**：无（审查任务）
- **依赖任务**：T11.2
- **兼容性约束**：全量审查
- **预估复杂度**：低

### 11.2 T12.2 性能与内存最终验证

- [ ] QEMU 验证：LFB 路径含动画交互场景桌面帧率 ≥ 30 FPS（spec 4.1.1）
- [ ] QEMU 验证：空闲无交互时跳帧零绘制（CPU 不被 GUI 占用）
- [ ] QEMU 验证：局部重绘生效（单个窗口变化仅重绘该区域，光标移动仅重绘新旧位置）
- [ ] QEMU 验证：GUI 内存占用 8bpp ≤ 2MB、LFB ≤ 8MB（spec 4.1.3）
- [ ] QEMU 验证：响应延迟（鼠标→光标 ≤ 1 帧，按键→视觉反馈 ≤ 2 帧，spec 4.1.6）
- [ ] QEMU 验证：连续创建/销毁窗口 100 次无崩溃；快速拖动 10 秒无残留（spec 4.2.1）
- **变更文件**：无（验证任务）
- **依赖任务**：T12.1
- **兼容性约束**：性能与可靠性最终验证
- **预估复杂度**：低

### 11.3 T12.3 最终全量回归与交付确认

- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 确认 41 单测全绿
- [ ] QEMU 验证：8bpp mode13h 与 LFB 32bpp 两条路径下界面布局/交互语义一致（spec 4.2.3）
- [ ] QEMU 验证：既有子系统（Kernel/Filesystem/Terminal/FileManager/Editor/CInterpreter/JVM/MicroPython/Boot）功能不受影响（spec 4.5.1）
- [ ] 确认变更范围：新增 11 个模块文件，修改 wm.c/gui.c/theme.h/filemgr.c/editor.c/terminal.c/devstudio.c/taskmgr.c
- **变更文件**：无（最终验证任务）
- **依赖任务**：T12.2
- **兼容性约束**：全量回归与交付确认
- **预估复杂度**：低

---

## 12. 任务依赖关系图（文字版 DAG）

```
Phase 2 (Theme API):
  T2.1 → T2.2 → T2.3 → T2.4 → T2.5

Phase 3 (Window Manager + Compositor):
  T2.5 → T3.1 → T3.2 → T3.3
                     → T3.4 → T3.5 → T3.6
  (T3.3 与 T3.4 并行，均依赖 T3.2)

Phase 4 (Desktop Shell):
  T3.6 → T4.1 → T4.2 → T4.3 → T4.4

Phase 5 (Taskbar):
  T4.4 → T5.1 → T5.2 → T5.3 → T5.4 → T5.5

Phase 6 (Start Menu):
  T5.5 → T6.1 → T6.2 → T6.3 → T6.4

Phase 7 (Animation System):
  T3.6 → T7.1 → T7.2 → T7.3 → T7.4
  (T7.2 同时依赖 T6.4，开始菜单动画接入)

Phase 8 (Control System):
  T2.5 + T3.6 → T8.1 → T8.2 → T8.3 → T8.4 → T8.5 → T8.6 → T8.7

Phase 9 (File Manager 改造):
  T8.7 → T9.1 → T9.2

Phase 10 (Editor/Terminal/DevStudio 改造):
  T9.2 → T10.1 → T10.2 → T10.3 → T10.4

部署与配置:
  T10.4 → T11.1 → T11.2

审查与最终验证:
  T11.2 → T12.1 → T12.2 → T12.3
```

---

## 13. 拓扑执行顺序清单

> 按此顺序逐任务执行，每完成一个 Phase 的验证任务后进入下一 Phase。

| 序号 | 任务 ID | 所属 Phase | 任务标题 | 依赖任务 | 预估复杂度 |
|------|---------|-----------|---------|---------|-----------|
| 1 | T2.1 | Phase 2 | 创建 theme_api.h 头文件 | - | 低 |
| 2 | T2.2 | Phase 2 | 实现 theme.c 运行时令牌表 | T2.1 | 中 |
| 3 | T2.3 | Phase 2 | theme.h 宏委托至 Theme API | T2.2 | 中 |
| 4 | T2.4 | Phase 2 | Theme API 初始化接入与分辨率自适应 | T2.3 | 低 |
| 5 | T2.5 | Phase 2 | Phase 2 验证 | T2.4 | 低 |
| 6 | T3.1 | Phase 3 | 创建 compositor.h/compositor.c | T2.5 | 中高 |
| 7 | T3.2 | Phase 3 | 创建 window.h/window.c | T3.1 | 高 |
| 8 | T3.3 | Phase 3 | 创建 event_queue.h/event_queue.c | T3.2 | 中 |
| 9 | T3.4 | Phase 3 | 创建 safe_callback.h/safe_callback.c | T3.2 | 中 |
| 10 | T3.5 | Phase 3 | wm.c 主循环委托至新模块 | T3.4 | 高 |
| 11 | T3.6 | Phase 3 | Phase 3 验证 | T3.5 | 低 |
| 12 | T4.1 | Phase 4 | 创建 desktop.h/desktop.c 框架与壁纸 | T3.6 | 中 |
| 13 | T4.2 | Phase 4 | 迁移桌面图标与选中/双击逻辑 | T4.1 | 中 |
| 14 | T4.3 | Phase 4 | 迁移桌面右键菜单与电源操作 | T4.2 | 中 |
| 15 | T4.4 | Phase 4 | Phase 4 验证 | T4.3 | 低 |
| 16 | T5.1 | Phase 5 | 创建 taskbar.h/taskbar.c 框架与居中布局 | T4.4 | 中 |
| 17 | T5.2 | Phase 5 | 实现运行中应用列表与焦点高亮 | T5.1 | 中 |
| 18 | T5.3 | Phase 5 | 实现时钟与系统状态区 | T5.2 | 低 |
| 19 | T5.4 | Phase 5 | 实现半透明/亚克力背景 | T5.3 | 中 |
| 20 | T5.5 | Phase 5 | Phase 5 验证 | T5.4 | 低 |
| 21 | T6.1 | Phase 6 | 创建 startmenu.h/startmenu.c 框架与分区布局 | T5.5 | 中 |
| 22 | T6.2 | Phase 6 | 实现搜索过滤与固定应用启动 | T6.1 | 中 |
| 23 | T6.3 | Phase 6 | 实现用户区/电源区与键盘导航 | T6.2 | 中 |
| 24 | T6.4 | Phase 6 | Phase 6 验证 | T6.3 | 低 |
| 25 | T7.1 | Phase 7 | 创建 animation.h/animation.c | T3.6 | 中 |
| 26 | T7.2 | Phase 7 | 动画接入开始菜单与窗口操作 | T7.1, T6.4 | 中 |
| 27 | T7.3 | Phase 7 | 动画全局开关与不阻塞主循环 | T7.2 | 低 |
| 28 | T7.4 | Phase 7 | Phase 7 验证 | T7.3 | 低 |
| 29 | T8.1 | Phase 8 | 创建 control.h/control.c 框架 | T2.5, T3.6 | 中高 |
| 30 | T8.2 | Phase 8 | 实现 Button/Label/Panel 基础控件 | T8.1 | 中 |
| 31 | T8.3 | Phase 8 | 实现 TextBox/TextArea/CheckBox/RadioButton | T8.2 | 中高 |
| 32 | T8.4 | Phase 8 | 实现 List/TreeView/Tab/ScrollBar | T8.3 | 中高 |
| 33 | T8.5 | Phase 8 | 实现 Menu/ContextMenu/Dialog | T8.4 | 中 |
| 34 | T8.6 | Phase 8 | 创建 focus_manager.c 与 gui.c 兼容委托 | T8.5 | 中 |
| 35 | T8.7 | Phase 8 | Phase 8 验证 | T8.6 | 低 |
| 36 | T9.1 | Phase 9 | filemgr.c 接入 Theme API 与 Control System | T8.7 | 中 |
| 37 | T9.2 | Phase 9 | Phase 9 验证 | T9.1 | 低 |
| 38 | T10.1 | Phase 10 | editor.c 改造 | T9.2 | 中 |
| 39 | T10.2 | Phase 10 | terminal.c 改造 | T10.1 | 中 |
| 40 | T10.3 | Phase 10 | devstudio.c 与 taskmgr.c 改造 | T10.2 | 中 |
| 41 | T10.4 | Phase 10 | Phase 10 验证与全量回归 | T10.3 | 低 |
| 42 | T11.1 | 部署配置 | 构建配置与清理脚本 | T10.4 | 低 |
| 43 | T11.2 | 部署配置 | 用户偏好持久化配置 | T11.1 | 低 |
| 44 | T12.1 | 审查验证 | 代码审查与设计一致性核对 | T11.2 | 低 |
| 45 | T12.2 | 审查验证 | 性能与内存最终验证 | T12.1 | 低 |
| 46 | T12.3 | 审查验证 | 最终全量回归与交付确认 | T12.2 | 低 |

---

## 14. 任务统计摘要

| 维度 | 数值 |
|------|------|
| 任务总数 | 46 |
| Phase 2（Theme API） | 5 |
| Phase 3（Window Manager + Compositor） | 6 |
| Phase 4（Desktop Shell） | 4 |
| Phase 5（Taskbar） | 5 |
| Phase 6（Start Menu） | 4 |
| Phase 7（Animation System） | 4 |
| Phase 8（Control System） | 7 |
| Phase 9（File Manager 改造） | 2 |
| Phase 10（Editor/Terminal/DevStudio 改造） | 4 |
| 部署与配置 | 2 |
| 审查与最终验证 | 3 |
| 高复杂度任务 | 3（T3.1, T3.2, T3.5） |
| 中高复杂度任务 | 6 |
| 中复杂度任务 | 18 |
| 低复杂度任务 | 19 |
| 触及 app_t 契约任务 | 3（T3.2, T3.4, 及回调调用点） |
| 修改 theme.h 宏任务 | 1（T2.3） |
| 影响 41 单测任务 | 12（需回归检查） |
| 新增模块文件 | 11（theme/compositor/window/desktop/taskbar/startmenu/animation/control/event_queue/focus_manager/safe_callback） |
| 修改既有文件 | 8（wm.c/gui.c/theme.h/filemgr.c/editor.c/terminal.c/devstudio.c/taskmgr.c） |

---

## 15. 兼容性约束矩阵

| 任务 ID | 触及 app_t 契约 | 修改 theme.h 宏 | 影响 41 单测 | 说明 |
|---------|----------------|----------------|-------------|------|
| T2.1-T2.2 | 否 | 否 | 否 | 新增独立文件 |
| T2.3 | 否 | **是** | 可能 | 宏从常量变为函数调用，需排查使用点 |
| T2.4-T2.5 | 否 | 否 | 可能 | 初始化接入 |
| T3.1 | 否 | 否 | 否 | 新增独立文件 |
| T3.2 | **是**（app_t 定义迁移，签名不变） | 否 | 可能 | 窗口管理拆分 |
| T3.3 | 否 | 否 | 否 | 新增独立文件 |
| T3.4 | **是**（回调经包装，签名不变） | 否 | 可能 | 异常隔离 |
| T3.5-T3.6 | 否 | 否 | **是** | 主循环重构 |
| T4.1-T4.4 | 否 | 否 | 可能 | 桌面拆分 |
| T5.1-T5.5 | 否 | 否 | 可能 | 任务栏重构 |
| T6.1-T6.4 | 否 | 否 | 可能 | 开始菜单重构 |
| T7.1-T7.4 | 否 | 否 | 可能 | 动画系统接入 |
| T8.1-T8.5 | 否 | 否 | 否 | 新增独立文件 |
| T8.6-T8.7 | 否 | 否 | **是** | gui.c 委托 |
| T9.1-T9.2 | 否 | 否 | **是** | 应用改造 |
| T10.1-T10.4 | 否 | 否 | **是** | 应用改造 |
| T11.1-T12.3 | 否 | 否 | 视情况 | 配置与验证 |

---

## 16. 风险关注任务清单

> 以下任务对应 design.md 2.8 的 10 项风险，执行时需特别关注。

| 风险 | 关注任务 | 缓解措施 |
|------|---------|---------|
| app_t 契约破坏 | T3.2, T3.4 | 兼容层保留 app_t 签名不变；每 Phase 回归 41 单测 + QEMU |
| theme.h 宏→函数调用编译错误 | T2.3 | 排查所有使用点，THEME_SCALE/THEME_SF 保留编译期常量 |
| Dirty Region 合成遗漏区域 | T3.1, T3.5 | 保守策略：首帧/全屏变化/刷新桌面强制全屏标记脏 |
| 动画系统阻塞主循环 | T7.2, T7.3 | anim_tick 非阻塞，每帧仅推进进度并标记脏 |
| setjmp/longjmp 裸机不可用 | T3.4 | 降级为返回值检查方案 |
| wm.c 拆分后全局状态丢失同步 | T3.2, T3.5 | 全局状态迁移至各模块内部静态变量，wm.c 保留兼容入口 |
| 8bpp 深色主题色板不足 | T2.2 | 复用 COL_UI_* 扩展色 + 壁纸扩展色 |
| 半透明/亚克力 8bpp 不可用 | T5.4 | 降级纯色，LFB 用 gfx_alpha_over_rgb |
| 内存占用超限 | T3.1, T7.1, T8.1 | 容量固定上限（脏区域 32/动画 16/事件 64） |
| 分阶段中间状态视觉不统一 | 所有 Phase 验证任务 | 兼容层保证旧应用视觉逐步统一但不阻断 |
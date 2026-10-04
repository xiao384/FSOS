# FSOS GUI 视觉对齐与编译器修复 — 编码任务规划（Feature: gui_visual_align）

> **任务规划依据**：
> - 需求规格：`.codeartsdoer/specs/gui_visual_align/spec.md`（1137 行，含 5.1~5.10 能力模块、21 项视觉差距 G01~G21、登录界面 8 类差距 G22~G29）
> - 技术设计：`.codeartsdoer/specs/gui_visual_align/design.md`（1172 行，含 6 大章节、14 项关键技术决策、5 阶段交付计划、9 项风险与回滚策略）
>
> **任务规划原则**：
> 1. **垂直切割**：按 design.md 5 阶段交付计划分组，每阶段独立可编译验证与回滚
> 2. **可验收**：每个任务验收标准 = 编译通过 + 既有单测全绿 + QEMU 视觉/交互验证
> 3. **原子性**：单任务变更文件 ≤ 5 个，单次编码会话可完成验证
> 4. **有序性**：任务按依赖关系排序，被依赖者在前，可拓扑排序执行
> 5. **契约保护**：所有任务不得破坏 app_t 回调契约（draw/on_key/on_mouse/on_tick/on_rmouse）与 user_verify 鉴权语义
>
> **统一验证命令**（所有任务完成后执行）：
> - 构建：`python first/tools/fsos.py build`
> - 验证：`python first/tools/fsos.py verify --timeout 25 --no-gdb`
>
> **关键约束**：
> - C 语言，CLion IDE，snake_case 函数命名（theme_get_color / theme_get_radius 等）
> - 不破坏 app_t 回调契约；不破坏 user_verify 鉴权与密码掩码安全
> - 裸机性能优先：保持 Dirty Region 局部重绘，动画不阻塞主循环
> - theme.h 宏已从常量变为函数调用，**不能在数组大小/switch-case 等需要编译期常量表达式处使用**（THEME_SCALE/THEME_SF 保留编译期常量）
> - 裸机 setjmp 不可靠：safe_callback 采用返回值检查方案
> - 每完成一个阶段必须编译 + 既有单测回归 + QEMU 视觉检查
> - 用户偏好：深色主题、半透明亚克力、圆角、柔和阴影、蓝色强调、高对比浅色文字、简洁精致
>
> **差距清单覆盖映射**：G01~G21（桌面/编译器）+ G22~G29（登录界面），共 29 项，分布于阶段 1~5。

---

## 1. 阶段 1：视觉令牌对齐与硬编码清理（低风险）

**写作指导**：本阶段对齐 theme.c 令牌表至概念图基准值，收敛圆角/间距，清理 gui.c 硬编码色值，统一文字截断。是后续所有阶段的视觉基础。核心风险是令牌值调整导致既有界面色调突变，需 8bpp 降级表同步调整并分阶段验证。覆盖 G06/G07/G08/G09/G18/G21。

### 1.1 T1.1 修改 theme.c 深色令牌表对齐概念图基准值

- [ ] 修改 `first/user/theme.c` 深色 LFB 令牌表 `dark_colors_lfb[]`：`COLOR_BG_PANEL` 由 `0x00112238` 改为 `0x001e1e2e`、`COLOR_ACCENT` 由 `0x005BC0FF` 改为 `0x004a9eff`、`COLOR_HOVER` 改为 `0x003a3a4e`、`COLOR_FIELD` 改为 `0x00161626`、`COLOR_BORDER` 改为 `0x00303046`，对齐概念图面板底色/强调蓝/槽灰/输入框/边界
- [ ] 在线色令牌对齐概念图 `#4caf50`（`COLOR_ONLINE` 或对应令牌）
- [ ] 进度条槽色令牌对齐概念图 `#3a3a4e`
- [ ] 同步调整深色 8bpp 降级令牌表 `dark_colors_8bpp[]` 至最接近的既有调色板索引（`COL_UI_BG_SOFT`/`COL_ACCENT`/`COL_TASK_HI` 等）
- [ ] 验证明度层级单调：壁纸明度 < 面板 < 标题栏 < 聚焦/按下
- **变更文件**：`first/user/theme.c`（修改令牌表）
- **依赖任务**：无（前序 gui_framework 已完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响既有单测（需回归）
- **验收标准**：编译通过；`theme_get_color(COLOR_BG_PANEL)` 返回 `0x001e1e2e`（LFB）；8bpp 路径降级值合理；既有单测全绿
- **优先级**：高 | **预估复杂度**：低（静态数组改值）

### 1.2 T1.2 调整 theme.c 圆角与间距基础值至概念图区间

- [ ] 修改 `first/user/theme.c` 圆角基础值：`RADIUS_PANEL_T` 由 8 改为 12、`RADIUS_WINDOW_T` 由 8 改为 12、`RADIUS_CTRL_T` 保持 6、`RADIUS_MENU_T` 调整至概念图观感
- [ ] 修改间距基础值：`PADDING_MD` 由 10 改为 14、`PADDING_LG` 保持 18、`PADDING_PANEL` 由 10 改为 16（对齐概念图面板内边距 16~20px、区块间距 12~16px）
- [ ] 确认圆角/间距经 `g_sf` 缩放后在 640x480 与 1920x1080 下均落在合理区间
- [ ] 排查 theme.h 中 `RADIUS_*`/`GRID_*` 宏使用点，确认无在数组大小/switch-case 等编译期常量上下文误用
- **变更文件**：`first/user/theme.c`（修改基础值）
- **依赖任务**：T1.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏委托关系；可能影响既有单测
- **验收标准**：编译通过；`theme_get_radius(RADIUS_PANEL_T)` 在默认缩放下返回 12；面板内边距测量落在 16~20px
- **优先级**：高 | **预估复杂度**：低

### 1.3 T1.3 新增 theme_get_blur_radius 毛玻璃模糊半径令牌

- [ ] 在 `first/user/theme_api.h` 声明 `int theme_get_blur_radius(void)`（查询毛玻璃模糊半径，返回 0 表示降级为半透明纯色）
- [ ] 在 `first/user/theme.c` 实现 `theme_get_blur_radius`：LFB 真彩且 `gfx_font_scale() >= 2`（性能档允许）时返回 8，否则返回 0
- [ ] 文档化降级策略：8bpp 或性能不足时返回 0，调用方退化为 `gfx_fill_rgb_alpha` 半透明纯色
- **变更文件**：`first/user/theme_api.h`（新增声明）、`first/user/theme.c`（新增实现）
- **依赖任务**：T1.1
- **兼容性约束**：不触及 app_t 契约；只新增不修改既有接口；不影响既有单测
- **验收标准**：编译通过；LFB 且 scale≥2 时返回 8，否则返回 0
- **优先级**：中 | **预估复杂度**：低

### 1.4 T1.4 新增 gfx_blur_rgb 毛玻璃模糊原语与 compositor_snapshot_backdrop

- [ ] 在 `first/kernel/drivers/gfx.h` 声明 `void gfx_blur_rgb(int x0, int y0, int x1, int y1, int radius)`（对指定区域执行盒式模糊，LFB 路径）
- [ ] 在 `first/kernel/drivers/gfx.c`（或对应驱动实现文件）实现盒式模糊算法：按 radius 窗口对区域内像素做均值，写回后台缓冲；8bpp 路径下为空实现（由调用方走降级分支）
- [ ] 在 `first/user/compositor.h` 声明 `void compositor_snapshot_backdrop(int x0, int y0, int x1, int y1, uint8_t* dst)`（快照背景区域供毛玻璃合成）
- [ ] 在 `first/user/compositor.c` 实现 `compositor_snapshot_backdrop`：从后台缓冲读取指定区域像素至 dst
- [ ] 性能保护：模糊仅对 Dock/面板/登录卡片等小区域，不对全屏；radius 钳制至 0..8
- **变更文件**：`first/kernel/drivers/gfx.h`（新增声明）、`first/kernel/drivers/gfx.c`（新增实现）、`first/user/compositor.h`（新增声明）、`first/user/compositor.c`（新增实现）
- **依赖任务**：T1.3
- **兼容性约束**：不触及 app_t 契约；只新增接口；不影响既有单测
- **验收标准**：编译通过；LFB 路径下 `gfx_blur_rgb` 对测试区域产生模糊效果；8bpp 路径下不崩溃
- **优先级**：中 | **预估复杂度**：中（盒式模糊算法）

### 1.5 T1.5 替换 taskbar/sidebar/window 硬编码圆角为令牌查询

- [ ] 修改 `first/user/taskbar.c`：Dock 圆角硬编码 22 改为 `theme_get_radius(RADIUS_PANEL_T)` 令牌查询
- [ ] 修改 `first/user/sidebar.c`：卡片圆角硬编码 18 改为 `theme_get_radius(RADIUS_PANEL_T)`；硬编码 pad=14/gap=10 改为 `theme_get_padding(PADDING_PANEL)`/`theme_get_padding(PADDING_MD)`
- [ ] 修改 `first/user/window.c`：窗口圆角硬编码 26（若存在）改为 `theme_get_radius(RADIUS_WINDOW_T)`
- [ ] 修改 `first/user/taskbar.c`：硬编码 gap=8/pad=16 改为 `theme_get_padding(PADDING_MD)`/`theme_get_padding(PADDING_PANEL)`
- [ ] 确认所有圆角/间距经令牌查询后，在 8bpp 与 LFB 路径下布局一致
- **变更文件**：`first/user/taskbar.c`、`first/user/sidebar.c`、`first/user/window.c`（修改硬编码为令牌查询）
- **依赖任务**：T1.2
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响既有单测
- **验收标准**：编译通过；Dock/面板/窗口圆角测量落在 12~16px；代码审查无硬编码圆角/间距字面量
- **优先级**：高 | **预估复杂度**：低（机械替换）

### 1.6 T1.6 gui.c 硬编码色值替换为 theme_get_color_idx 令牌

- [ ] 修改 `first/user/gui.c`：`gui_title_bar`/`gui_status_bar`/`gui_textbox`/`gui_dialog_form`/`gui_dialog_confirm` 中所有硬编码 `COL_TITLEBG`/`COL_LBLUE`/`COL_PANEL`/`COL_FIELD` 等替换为 `theme_get_color_idx(COLOR_*)` 对应令牌查询
- [ ] 保留 `gui_dialog_form`/`gui_dialog_confirm` 内 `kb_wait()` 阻塞循环（改为事件队列会破坏调用方同步语义），但绘制走令牌
- [ ] 确认 `app.c`（用户管理界面 `screen_admin` 等）调用 `gui.c` 旧控件后视觉与新主题一致
- **变更文件**：`first/user/gui.c`（修改硬编码色值）
- **依赖任务**：T1.1
- **兼容性约束**：不触及 app_t 契约；gui.c 函数签名不变；可能影响既有单测
- **验收标准**：编译通过；代码审查 gui.c 无硬编码 `COL_*` 色值；用户管理界面视觉与新主题一致
- **优先级**：中 | **预估复杂度**：低（机械替换，覆盖面广）

### 1.7 T1.7 各模块文字绘制改用 cjk_ui_text_ellipsis 截断

- [ ] 修改 `first/user/shell.c`：顶栏/桌面图标标签/提示文字使用 `cjk_ui_text_ellipsis`（带省略号）替代 `cjk_text` 直绘，按可用宽度截断
- [ ] 修改 `first/user/sidebar.c`：面板内提示/状态文字超宽时按字符边界截断
- [ ] 修改 `first/user/taskbar.c`：Dock 提示文字截断
- [ ] 修改 `first/user/devstudio.c`：状态栏快捷键提示按窗口宽度截断（修复 "Esc / Ctr" 类截断）
- [ ] 确认截断发生在完整字符边界（中英文混排不出现半个字符），超宽有省略提示
- **变更文件**：`first/user/shell.c`、`first/user/sidebar.c`、`first/user/taskbar.c`、`first/user/devstudio.c`（修改文字绘制）
- **依赖任务**：T1.5
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响既有单测
- **验收标准**：编译通过；640x480 下各界面文字无半个字符，超宽有省略号；底部快捷键提示完整呈现
- **优先级**：中 | **预估复杂度**：低

### 1.8 T1.8 阶段 1 验证（编译 + 单测 + QEMU 视觉一致）

- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 确认既有单测全绿
- [ ] QEMU 启动桌面，确认面板底色对齐 `#1e1e2e`、强调色对齐 `#4a9eff`、圆角收敛至 12~16px
- [ ] QEMU 验证：8bpp 与 LFB 两条路径下布局一致，差异仅限质感降级
- [ ] QEMU 验证：既有 8 应用（关于/用户/时钟/设置/开发/编辑器/文件管理器/磁盘工具）视觉正常，文字无截断
- [ ] 确认无回归：gui.c 旧控件经令牌替换后视觉统一
- **变更文件**：无（验证任务）
- **依赖任务**：T1.7
- **兼容性约束**：全量回归检查
- **验收标准**：编译通过 + 单测全绿 + 视觉对齐概念图基准
- **优先级**：高 | **预估复杂度**：低

---

## 2. 阶段 2：Dock 去重与控制面板精简（中风险）

**写作指导**：本阶段重构 Dock 去重合并、运行指示、控制面板用户卡精简、进度条修复、Toggle 联动主题。覆盖 G01/G03/G04/G05/G09/G10/G11/G12/G13。核心风险是 Dock 去重合并算法错误导致图标缺失或命中错乱。

### 2.1 T2.1 taskbar.c 实现 Dock 去重合并算法

- [ ] 修改 `first/user/taskbar.c`：`g_dock[]` 结构增加 `app_ref`/`running`/`focused` 字段，显式声明 `dock_app_ref(int dock_idx) -> int app_idx` 映射表（固定项 action 字段与 g_app[] 下标对应关系）
- [ ] 重构 `taskbar_draw` 为去重合并算法：构建栈上 `dock_item_t merged[NDOCK+NAPP]`，遍历固定项加入 merged，再遍历运行中应用（`g_app[]` open=1），若 `app_ref` 已在 merged 则更新 `running=1`/`focused`，否则追加
- [ ] 合并后 `merged[]` 数量等于固定项与运行项的去重并集；加断言验证
- [ ] `taskbar_hit_action` 同步走合并后 `merged[]` 列表命中，点击行为按"焦点则最小化、最小化则还原并聚焦、非焦点则聚焦"规则
- **变更文件**：`first/user/taskbar.c`（重构绘制与命中）
- **依赖任务**：T1.8（阶段 1 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；可能影响既有单测
- **验收标准**：编译通过；文件管理器运行中时 Dock 仅出现一次；多个应用运行时每个仅出现一次
- **优先级**：高 | **预估复杂度**：中（去重合并算法 + 映射表）

### 2.2 T2.2 taskbar.c 运行指示点与焦点高亮

- [ ] 修改 `first/user/taskbar.c` `taskbar_draw` 合并循环：所有 `running` 项绘制底部运行指示小圆点（`COLOR_ACCENT` 或专用令牌），清晰可辨
- [ ] `focused` 项额外绘制高亮背景（与运行指示、悬停高亮可区分）
- [ ] 运行指示对所有运行中应用生效（不仅焦点应用），修复 G12
- [ ] 悬停高亮保留（`COLOR_HOVER`），移出恢复常态
- **变更文件**：`first/user/taskbar.c`（修改绘制）
- **依赖任务**：T2.1
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；应用运行中时该项下方有运行指示；焦点应用有额外高亮；多个应用运行时各自均有指示
- **优先级**：高 | **预估复杂度**：低

### 2.3 T2.3 taskbar/sidebar 毛玻璃质感应用

- [ ] 修改 `first/user/taskbar.c` Dock 背景绘制：调用 `theme_get_blur_radius()`，>0 时 `compositor_snapshot_backdrop` + `gfx_blur_rgb` + `gfx_fill_rgb_alpha` 半透明叠加呈现毛玻璃；==0 时退化为半透明纯色
- [ ] 修改 `first/user/sidebar.c` 控制面板背景同理应用毛玻璃质感
- [ ] 8bpp 或性能不足时 `theme_get_blur_radius` 返回 0，退化为半透明纯色，布局不变
- [ ] 性能保护：模糊仅对 Dock/面板区域，不对全屏；模糊期间帧率不低于 30 FPS
- **变更文件**：`first/user/taskbar.c`、`first/user/sidebar.c`（修改背景绘制）
- **依赖任务**：T1.4、T2.2
- **兼容性约束**：不触及 app_t 契约；可能影响既有单测
- **验收标准**：LFB 且性能允许时 Dock/面板呈毛玻璃质感，背景可感知；8bpp 降级为半透明纯色，布局不变
- **优先级**：中 | **预估复杂度**：中

### 2.4 T2.4 sidebar.c 用户卡精简移除时钟/日期

- [ ] 修改 `first/user/sidebar.c` `sidebar_draw` 用户卡区域：移除 `clk`/`dfull`/`dbrev` 时钟与日期绘制，仅保留头像 + 用户名 + 在线绿点 + 展开箭头
- [ ] 时间信息统一由顶栏承载，消除 G04 时间信息重复
- [ ] 消除 G05 用户卡层级过深（移除时钟+在线+日期多余堆叠）
- [ ] 在线绿点语义明确（`COLOR_ONLINE`），与用户会话真实状态一致
- **变更文件**：`first/user/sidebar.c`（修改用户卡绘制）
- **依赖任务**：T1.8
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；用户卡含头像/用户名/在线绿点/展开箭头；面板内不重复显示顶栏时间信息
- **优先级**：高 | **预估复杂度**：低

### 2.5 T2.5 sidebar.c 进度条移除最小可视宽度

- [ ] 修改 `first/user/sidebar.c` `bar()` 函数：移除 `if (fw < 6) fw = 6` 最小可视宽度逻辑，改为 `fw = w * pct / 100` 直接按比例填充
- [ ] 极小百分比允许窄条或仅绘制边框，视觉占比与数值一致（修复 G10）
- [ ] 内存/磁盘进度条填充宽度与显示数值比例一致（允许 ±2% 渲染误差）
- **变更文件**：`first/user/sidebar.c`（修改 bar 函数）
- **依赖任务**：T2.4
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；内存使用率 5% 时进度条填充占比约 5%，不显著放大
- **优先级**：中 | **预估复杂度**：低

### 2.6 T2.6 sidebar.c 默认展开与 Toggle 联动主题

- [ ] 修改 `first/user/sidebar.c` `sidebar_init`：`g_target=1`/`g_open=1` 默认展开（修复 G03 控制面板默认未呈现），首次进入桌面即呈现面板；保留用户手动收起后记忆状态
- [ ] 修改 `sidebar_on_click` 快捷操作区：Wi-Fi Toggle 切换 `g_wifi` 并更新网络状态显示
- [ ] 蓝牙 Toggle 切换 `g_bt`
- [ ] 深色模式 Toggle：`g_night` 与 `theme_get_mode()==THEME_MODE_DARK` 保持同步，切换时调用 `theme_set_mode(g_night ? THEME_MODE_DARK : THEME_MODE_LIGHT)` + `compositor_invalidate_all()` 全屏重绘（修复 G11/G13）
- [ ] 文案由"夜间模式"改为"深色模式"，消除与系统默认深色主题的语义矛盾（修复 G13）
- [ ] `sidebar_init` 时 `g_night = (theme_get_mode() == THEME_MODE_DARK)` 初始化同步
- **变更文件**：`first/user/sidebar.c`（修改 init 与 Toggle 联动）
- **依赖任务**：T2.5
- **兼容性约束**：不触及 app_t 契约；可能影响既有单测
- **验收标准**：编译通过；首次进入桌面面板展开；点击深色模式 Toggle 系统主题实际切换并界面重绘；文案自洽无矛盾
- **优先级**：高 | **预估复杂度**：中

### 2.7 T2.7 阶段 2 验证（编译 + 单测 + QEMU Dock/面板）

- [ ] 执行构建与验证命令，确认编译通过 + 既有单测全绿
- [ ] QEMU 验证：Dock 图标不重复（文件管理器/显示器等运行中仅出现一次）；运行指示点对所有运行中应用生效；焦点高亮可区分
- [ ] QEMU 验证：控制面板默认展开；用户卡仅含头像/用户名/绿点/箭头，无时间重复；进度条小占比不失真
- [ ] QEMU 验证：深色模式 Toggle 切换后系统主题同步切换、界面重绘、文案自洽
- [ ] QEMU 验证：LFB 毛玻璃质感、8bpp 降级纯色；面板展开/收起 50 次无崩溃
- **变更文件**：无（验证任务）
- **依赖任务**：T2.6、T2.3
- **兼容性约束**：全量回归检查
- **验收标准**：编译通过 + 单测全绿 + Dock/面板视觉与交互对齐概念图
- **优先级**：高 | **预估复杂度**：低

---

## 3. 阶段 3：主循环接入与窗口动画（高风险）

**写作指导**：本阶段将已实现但未启用的事件队列优先级分发、safe_callback 包装、窗口动画接入主循环，并强化背景窗口弱化。覆盖 G15/G16/G20。核心风险是事件队列分发器优先级错误导致事件丢失/乱序，保留 wm_demo_run 内联处理逻辑作回滚参考。

### 3.1 T3.1 event_queue 实现优先级分发器

- [ ] 修改 `first/user/event_queue.h`：新增 `event_priority_t` 枚举（`PRIO_CTX_MENU=0 > PRIO_START_MENU > PRIO_TASKBAR > PRIO_WINDOW > PRIO_DESKTOP`，含 `PRIO_COUNT`）、`event_handler_fn` 类型（`int (*)(const gui_event_t* ev)`，返回 1=已消费）、声明 `event_queue_register_handler(event_priority_t prio, event_handler_fn fn)`
- [ ] 修改 `first/user/event_queue.c`：实现 `event_queue_register_handler`（静态数组 `g_handlers[PRIO_COUNT]`，同一优先级仅保留最后注册的）、实现 `event_queue_dispatch`（按优先级依次调用已注册处理器，直至某处理器返回 1；分发完成后清空队列）
- [ ] 在 `event_queue_poll_from_drivers` 中增加高频鼠标移动节流：连续 `EV_MOUSE_MOVE` 仅保留最新一个
- **变更文件**：`first/user/event_queue.h`、`first/user/event_queue.c`（新增分发实现）
- **依赖任务**：T2.7（阶段 2 完成）
- **兼容性约束**：不触及 app_t 契约；只新增不修改既有接口（dispatch 从空实现变为完整实现）；不影响既有单测
- **验收标准**：编译通过；注册处理器后 dispatch 按优先级调用；高频鼠标移动节流生效
- **优先级**：高 | **预估复杂度**：中

### 3.2 T3.2 wm.c 主循环接入事件队列与优先级分发

- [ ] 修改 `first/user/wm.c` `wm_demo_run`：初始化时注册 5 优先级处理器（`PRIO_CTX_MENU`→ctx_menu_handler、`PRIO_START_MENU`→start_menu_handler、`PRIO_TASKBAR`→taskbar_handler、`PRIO_WINDOW`→window_handler、`PRIO_DESKTOP`→desktop_handler）
- [ ] 主循环改为：`event_queue_poll_from_drivers()` 采集入队 → `event_queue_dispatch()` 按优先级分发 → `anim_tick()` → `rtc_update()` → 脏帧判定 → `compositor_compose`/`compositor_flip` → `hlt`
- [ ] 各处理器内部迁移 `wm_demo_run` 内联的 `sidebar_on_click`/`ctx_hit`/`startmenu`/`taskbar_hit_action`/`win_hit`/`icon_hit` 处理逻辑
- [ ] 保留旧内联处理逻辑作回滚参考（`#ifdef LEGACY_EVENT_LOOP` 或注释）
- **变更文件**：`first/user/wm.c`（主循环重构）
- **依赖任务**：T3.1
- **兼容性约束**：不触及 app_t 契约；不修改 theme.h 宏；**影响既有单测**（主循环重构需回归）
- **验收标准**：编译通过；快速连续交互事件不丢失、按序处理；快速移动鼠标光标跟随无显著延迟
- **优先级**：高 | **预估复杂度**：高（主循环重构，处理器迁移）

### 3.3 T3.3 wm.c 主循环全量替换 safe_callback 包装

- [ ] 修改 `first/user/wm.c` 主循环与 `wm_draw_all`：所有 `a->draw`/`a->on_key`/`a->on_mouse`/`a->on_tick`/`a->on_rmouse` 直接调用替换为 `safe_callback_draw`/`safe_callback_on_key`/`safe_callback_on_mouse`/`safe_callback_on_tick`/`safe_callback_on_rmouse`
- [ ] `PRIO_WINDOW` 处理器内部调用 `safe_callback_on_key`/`safe_callback_on_mouse`，对应用而言仍是 `on_key(k)`/`on_mouse(x,y,ldown)` 调用，签名不变
- [ ] 代码审查确认无遗漏的直接回调调用
- [ ] safe_callback 采用返回值检查方案（裸机 setjmp 不可靠），异常时标记窗口异常并关闭、标记脏区域
- **变更文件**：`first/user/wm.c`（回调调用替换）
- **依赖任务**：T3.2
- **兼容性约束**：**触及 app_t 契约**（回调经包装层调用，但签名不变）；可能影响既有单测
- **验收标准**：编译通过；某应用回调异常时该窗口被隔离关闭，桌面与其他窗口不受影响
- **优先级**：高 | **预估复杂度**：中

### 3.4 T3.4 window.c 窗口动画状态机

- [ ] 修改 `first/user/window.h`：新增 `wm_anim_t` 结构（`anim_id`/`from_x,y,w,h`/`to_x,y,w,h`）、声明 `wm_window_anim_begin(app_t* a, anim_type_t type, int to_x, int to_y, int to_w, int to_h)`、`wm_window_anim_get_geom(app_t* a, int* x, int* y, int* w, int* h)`
- [ ] 修改 `first/user/window.c`：实现 `static wm_anim_t g_wm_anim[NAPP]`，`wm_window_anim_begin` 调用 `anim_create(type, theme_get_anim_duration(ANIM_WINDOW_T))` 记录起止几何，返回 `anim_id`（`ANIM_INVALID` 表示动画禁用或池满，调用方即时切换）
- [ ] 实现 `wm_window_anim_get_geom`：按 `anim_get_progress`（0..1000 定点）插值返回当前帧几何，动画未活跃时返回 `a->x/y/w/h`；插值几何钳制至屏幕范围
- [ ] 动画完成时 `anim_id=ANIM_INVALID`，几何返回 `a->x/y/w/h`
- **变更文件**：`first/user/window.h`、`first/user/window.c`（新增动画状态机）
- **依赖任务**：T3.3
- **兼容性约束**：不触及 app_t 契约（`app_t::draw` 仍接收客户区几何）；只新增接口；可能影响既有单测
- **验收标准**：编译通过；动画期间 `wm_window_anim_get_geom` 返回插值几何；动画禁用时即时返回目标几何
- **优先级**：高 | **预估复杂度**：中

### 3.5 T3.5 window.c 窗口操作接入动画

- [ ] 修改 `first/user/wm.c`/`window.c`：`close_app` 调用 `wm_window_anim_begin(a, ANIM_WINDOW_CLOSE, ...)`；最小化调用 `wm_window_anim_begin(a, ANIM_WINDOW_MINIMIZE, dock_x, dock_y, 48, 48)`；还原调用 `wm_window_anim_begin(a, ANIM_WINDOW_RESTORE, a->ox, a->oy, a->ow, a->oh)`；打开调用 `wm_window_anim_begin(a, ANIM_WINDOW_OPEN, ...)`
- [ ] 修改 `wm_draw_window`：使用 `wm_window_anim_get_geom` 返回的插值几何而非 `a->x/y/w/h`，按 progress 缩放/淡入/淡出
- [ ] 动画期间窗口区域经 `compositor_invalidate` 标记脏，动画结束停止标记
- [ ] 动画关闭（`anim_get_enabled()==0`）时 `anim_create` 返回 `ANIM_INVALID`，即时切换无动画
- [ ] 动画中断（动画中窗口被再次操作）立即终止动画并清除标记，进入最终状态
- **变更文件**：`first/user/wm.c`、`first/user/window.c`（接入动画）
- **依赖任务**：T3.4
- **兼容性约束**：不触及 app_t 契约；可能影响既有单测
- **验收标准**：编译通过；打开/关闭/最小化/还原窗口播放 100~250ms 动画；动画关闭设置生效时即时切换；动画期间系统可交互
- **优先级**：高 | **预估复杂度**：中

### 3.6 T3.6 window.c 背景窗口弱化

- [ ] 修改 `first/user/window.c` `wm_draw_window` 失焦分支：标题栏明度再降 15%、阴影偏移减半、边框改用 `COLOR_BORDER`（非 `COLOR_BORDER_FOCUS`）
- [ ] 聚焦窗口阴影偏移加倍、边框用 `COLOR_BORDER_FOCUS`，焦点突出可明确区分
- [ ] 修复 G20 背景窗口层叠混乱，前景内容清晰不被背景干扰
- **变更文件**：`first/user/window.c`（修改失焦绘制）
- **依赖任务**：T3.5
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；两个窗口层叠时焦点窗口明确可辨，背景窗口标题栏变暗、阴影收敛
- **优先级**：中 | **预估复杂度**：低

### 3.7 T3.7 阶段 3 验证（编译 + 单测 + QEMU 主循环/动画）

- [ ] 执行构建与验证命令，确认编译通过 + 既有单测全绿
- [ ] QEMU 验证：事件有序分发，快速连续交互不丢失/乱序；高频鼠标移动节流生效
- [ ] QEMU 验证：窗口打开/关闭/最小化/还原播放过渡动画，流畅不阻塞；动画关闭后即时切换
- [ ] QEMU 验证：背景窗口弱化，焦点突出；动画期间系统可交互，动画结束该区域不再重绘
- [ ] QEMU 验证：app_t 回调契约不变，既有 8 应用正常运行；连续创建/销毁窗口 100 次无崩溃
- [ ] QEMU 验证：某应用回调异常时该窗口隔离关闭，桌面不受影响
- **变更文件**：无（验证任务）
- **依赖任务**：T3.6
- **兼容性约束**：全量回归检查
- **验收标准**：编译通过 + 单测全绿 + 主循环/动画/隔离功能正常
- **优先级**：高 | **预估复杂度**：低

---

## 4. 阶段 4：编译器呈现修复与设置联动（高风险）

**写作指导**：本阶段修复 DevStudio Python 运行全屏文本失真，实现设置界面主题/动画开关联动。覆盖 G14/G17。核心风险是编译器呈现修复不彻底（仍有全屏文本路径）与设置项联动破坏既有设置语义。

### 4.1 T4.1 mp_entry.c 移除全屏文本并新增 mp_fsos_run_buffered

- [ ] 修改 `first/micropython/ports/fsos/mp_entry.c` `mp_fsos_run`：移除 `vga_clear(COL_BLACK)` 清屏与 `fsos_repl()` 全屏文本 REPL 调用
- [ ] 新增 `mp_fsos_run_buffered()`：REPL 输入经 `console_emit` 缓冲，由终端窗口/DevStudio 输出面板 `console_drain` 回填至图形化输出区；REPL 退出由特定按键（Ctrl+D）触发
- [ ] 全量搜索 `vga_clear(COL_BLACK)`/`fsos_repl` 调用点，确认无残留全屏文本直写
- [ ] 保留 `mp_fsos_run_str` 用于 DevStudio 运行 `.py` 文件（已有缓冲机制）
- **变更文件**：`first/micropython/ports/fsos/mp_entry.c`（修改 + 新增接口）
- **依赖任务**：T3.7（阶段 3 完成）
- **兼容性约束**：不触及 app_t 契约；不修改构建脚本；可能影响既有单测
- **验收标准**：编译通过；运行 `.py` 程序界面保持图形化，文字清晰可辨，无全屏文本失真
- **优先级**：高 | **预估复杂度**：中

### 4.2 T4.2 lang.c py_run 改走缓冲接口

- [ ] 修改 `first/user/lang.c` `py_run`：`src` 非空仍走 `mp_fsos_run_str(src)`；`src` 为空时 `mp_fsos_run(MP_MODE_REPL)` 改为 `mp_fsos_run_buffered()`
- [ ] 确认运行输出统一经 `console_emit` 缓冲 → `console_drain` 回填至 DevStudio 输出面板或终端输出区
- [ ] 禁止绕过呈现层直接把输出打到全屏文本
- **变更文件**：`first/user/lang.c`（修改 py_run）
- **依赖任务**：T4.1
- **兼容性约束**：不触及 app_t 契约；可能影响既有单测
- **验收标准**：编译通过；终端运行 Python 进入图形化 REPL，输出回填至终端输出区
- **优先级**：高 | **预估复杂度**：低

### 4.3 T4.3 devstudio.c 输出面板文字截断与状态反馈

- [ ] 修改 `first/user/devstudio.c`：状态栏快捷键提示按窗口宽度走 `cjk_ui_text_ellipsis` 截断
- [ ] 输出面板文字超长时按可读规则保留尾部或提供滚动，不越界不错位
- [ ] 运行状态可感知：发起运行 1 秒内出现"正在运行"反馈；运行成功/失败显示明确状态；错误信息可读中文
- [ ] 运行期间界面保持可响应（不冻结主循环超过单帧预算）；运行超时自动终止并返回界面
- [ ] 既有编译运行快捷键语义不变
- **变更文件**：`first/user/devstudio.c`（修改输出面板与状态）
- **依赖任务**：T4.2
- **兼容性约束**：不触及 app_t 契约；可能影响既有单测
- **验收标准**：编译通过；运行产生输出完整显示在输出面板；运行失败给出明确错误信息；连续运行 20 次无内存持续增长
- **优先级**：高 | **预估复杂度**：中

### 4.4 T4.4 wm.c d_settings 可交互控件联动主题/动画

- [ ] 修改 `first/user/wm.c`：新增 `settings_model_t` 结构（`theme_mode_t theme`/`int anim_enabled`/`int wifi`/`int bluetooth`）与 `static settings_model_t g_settings`、`settings_model_get`/`settings_model_set`（static）
- [ ] `d_settings` 改为可交互控件：使用 `control_t` 复选框/开关，"深色主题"项 `on_change` 调用 `theme_set_mode` + `compositor_invalidate_all`，"桌面动画"项 `on_change` 调用 `anim_set_enabled`
- [ ] 状态文本由 `theme_get_mode()`/`anim_get_enabled()` 推导，不再硬编码"开启"文本
- [ ] `settings_model_set` 触发全屏脏标记，主题切换全屏生效
- [ ] 修复 G14 设置项未联动
- **变更文件**：`first/user/wm.c`（d_settings 改造）
- **依赖任务**：T4.3
- **兼容性约束**：不触及 app_t 契约；可能影响既有单测
- **验收标准**：编译通过；切换深色主题设置 → 系统主题实际切换、界面重绘；切换桌面动画设置 → 窗口/菜单动画实际启用或停用
- **优先级**：高 | **预估复杂度**：中

### 4.5 T4.5 阶段 4 验证（编译 + 单测 + QEMU 编译器/设置）

- [ ] 执行构建与验证命令，确认编译通过 + 既有单测全绿
- [ ] QEMU 验证：在 DevStudio 运行 `.py` 程序，界面保持图形化，文字清晰可辨，无全屏文本失真
- [ ] QEMU 验证：运行 `.c`/`.java` 程序界面保持图形化；输出回填至输出面板；运行状态可感知；错误信息可读
- [ ] QEMU 验证：运行含死循环程序超时后自动返回界面，桌面可继续操作；连续运行 20 次无崩溃
- [ ] QEMU 验证：设置界面切换深色主题 → 全屏同步更新；切换桌面动画 → 窗口操作动画启用/停用
- **变更文件**：无（验证任务）
- **依赖任务**：T4.4
- **兼容性约束**：全量回归检查
- **验收标准**：编译通过 + 单测全绿 + 编译器呈现图形化 + 设置项真实联动
- **优先级**：高 | **预估复杂度**：低

---

## 5. 阶段 5：登录界面图形化改造（高风险）

**写作指导**：本阶段将登录/切换用户界面从终端风格 TUI 改造为现代图形化，事件驱动，支持鼠标/触屏，保持 user_verify 鉴权与密码掩码安全。覆盖 G22~G29。核心风险是鉴权回归与鼠标命中/绘制不一致。保留 `screen_login_legacy` 旧实现作回滚。

### 5.1 T5.1 app.c 新增 login_measure 几何推导

- [ ] 修改 `first/user/app.c`：新增 `login_layout_t` 结构（`card_x/y/w/h`/`brand_y`/`list_y/list_h`/`pass_y`/`btn_y`/`tip_y`/`item_h/item_gap`）、`login_measure(login_layout_t* L)`（static）
- [ ] `login_measure` 按分辨率与令牌推导卡片几何：`card_w = clamp(VGA_W * 3 / 8, 280, VGA_W - 80)`，`card_h` 由内容（品牌+列表+密码框+按钮+提示）推导，不再硬上限 250/176
- [ ] 卡片水平与垂直居中；各区块按统一间距网格（`PADDING_PANEL`/`PADDING_MD`/`PADDING_LG`）排布
- [ ] 修复 G22 窗口尺寸过小不随分辨率放大、G24 信息密度失衡
- **变更文件**：`first/user/app.c`（新增几何推导）
- **依赖任务**：T4.5（阶段 4 完成）
- **兼容性约束**：不触及 app_t 契约；不修改 user_verify；不影响既有单测
- **验收标准**：编译通过；640x480 下卡片完整可见不越界；1920x1080 下卡片按比例放大、核心内容清晰可辨
- **优先级**：高 | **预估复杂度**：中

### 5.2 T5.2 app.c 新增 login_hit_test 命中测试

- [ ] 修改 `first/user/app.c`：新增 `login_hit_kind_t` 枚举（`LOGIN_HIT_NONE`/`LOGIN_HIT_USER_ITEM`/`LOGIN_HIT_PASS_FIELD`/`LOGIN_HIT_LOGIN_BTN`/`LOGIN_HIT_OUTSIDE`）、`login_hit_t` 结构、`login_hit_test(const login_layout_t* L, int mx, int my, login_hit_t* out)`（static）
- [ ] `login_hit_test` 使用 `login_measure` 推导的 `login_layout_t`，命中共源（绘制与命中几何一致）
- [ ] 可点击区域不小于令牌间距，与视觉区域一致
- [ ] 修复 G29 触屏/鼠标不可操作
- **变更文件**：`first/user/app.c`（新增命中测试）
- **依赖任务**：T5.1
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；点击用户项/登录按钮/密码框命中区域与视觉区域一致
- **优先级**：高 | **预估复杂度**：中

### 5.3 T5.3 app.c 新增 login_draw_brand 品牌标识

- [ ] 修改 `first/user/app.c`：新增 `login_draw_brand(int x, int y, int w)`（static），绘制品牌标识：强调蓝（`COLOR_ACCENT`）徽标方块 + "FSOS" 品牌名（白色加粗）+ "v0.2" 版本号（次文字色）
- [ ] 品牌标识位置在卡片顶部居中，品牌名正确不得因渲染导致 `FSBB` 类误读
- [ ] 品牌徽标使用品牌色（强调蓝）强化，与顶栏标识风格一致
- [ ] 修复 G28 品牌标识弱、易误读
- **变更文件**：`first/user/app.c`（新增品牌绘制）
- **依赖任务**：T5.1
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；卡片顶部品牌名"FSOS"清晰可读无误读，徽标使用强调蓝
- **优先级**：中 | **预估复杂度**：低

### 5.4 T5.4 app.c screen_login 改为事件驱动主循环

- [ ] 修改 `first/user/app.c` `screen_login`：保留旧实现为 `screen_login_legacy`（回滚备用），重写 `screen_login` 为事件驱动
- [ ] 主循环改为：`login_measure(&L)` → `login_draw(...)` → `event_queue_poll_from_drivers()` → `event_queue_pop(&ev)` → 处理 `EV_KEY`（↑↓选择/Home/End跳首尾/Enter提交或进密码/Esc返回/BS退格）与 `EV_MOUSE_LEFT`（`login_hit_test` 命中用户项/登录按钮/密码框）
- [ ] 提交登录调用 `user_verify(sel, pass)` 不变；校验成功 `g_session = sel` 返回进桌面；失败 `msg = "密码错误"` 停留登录界面
- [ ] 密码缓冲 `pass[16]`/`passlen`/掩码 `*` 不变（兼容性红线）
- [ ] 登录界面静置无操作时不产生重绘（走合成器脏区机制）
- **变更文件**：`first/user/app.c`（screen_login 重写）
- **依赖任务**：T5.2、T5.3
- **兼容性约束**：**不修改 user_verify 鉴权语义**；不触及 app_t 契约；可能影响既有单测
- **验收标准**：编译通过；正确密码登录成功进桌面；错误密码停留登录界面与改造前判定一致；静置无重绘
- **优先级**：高 | **预估复杂度**：高（主循环重写，事件处理）

### 5.5 T5.5 app.c 密码输入框视觉反馈与聚焦环

- [ ] 修改 `first/user/app.c` `login_draw`：密码输入阶段（state==1）绘制输入框（`COLOR_FIELD` 底 + `COLOR_BORDER_FOCUS` 聚焦环 + 光标块）
- [ ] 实时以掩码 `*` 反映已输入长度，输入字符掩码逐字增加、退格同步减少
- [ ] 焦点环：选中用户项/密码框/登录按钮绘制 `COLOR_BORDER_FOCUS` 描边，与选中态背景、悬停态可区分
- [ ] 非颜色线索：选中项除高亮底色外增加描边/前缀标记；错误提示除红色外有文字说明
- [ ] 修复 G25 密码输入无反馈、G27 无焦点指示
- **变更文件**：`first/user/app.c`（修改密码框与焦点绘制）
- **依赖任务**：T5.4
- **兼容性约束**：不修改密码掩码安全；不影响既有单测
- **验收标准**：编译通过；进入密码阶段出现明确输入框与聚焦指示；输入字符掩码逐字增加；焦点环与选中态可区分
- **优先级**：高 | **预估复杂度**：中

### 5.6 T5.6 app.c 底部提示分离与边界对比度

- [ ] 修改 `first/user/app.c` `login_draw`：底部提示行与登录按钮分离排布，按钮在密码框下方（间距 `PADDING_MD`），提示行在卡片底部（与按钮间距 `PADDING_LG`）
- [ ] 提示文字完整呈现不截断，与按钮互不重叠（修复 G26 底部提示栏拥挤/重叠）
- [ ] 卡片边界清晰：描边 + 阴影 + 明度差共同保证卡片与壁纸可区分；深色壁纸上边界不模糊（修复 G23 边界对比度不足）
- [ ] 8bpp 降级路径下边界仍清晰可辨，仅质感降级
- [ ] 键盘导航提示完整：`Up/Down/Home/End/Enter/Esc` 等
- **变更文件**：`first/user/app.c`（修改底部排布与边界）
- **依赖任务**：T5.5
- **兼容性约束**：不触及 app_t 契约；不影响既有单测
- **验收标准**：编译通过；登录按钮与底部提示行互不重叠、间隔清晰；卡片边界在深色壁纸上清晰可辨
- **优先级**：中 | **预估复杂度**：低

### 5.7 T5.7 阶段 5 验证（编译 + 单测 + QEMU 登录界面）

- [ ] 执行构建与验证命令，确认编译通过 + 既有单测全绿
- [ ] QEMU 验证：登录界面图形化呈现，卡片居中自适应，640x480 与 1920x1080 下布局合理
- [ ] QEMU 验证：键盘 ↑↓/Home/End/Enter/Esc/BS 导航正常；鼠标点击用户项/登录按钮/密码框命中正确
- [ ] QEMU 验证：密码输入框有聚焦环与光标，掩码逐字反馈；品牌标识"FSOS"清晰无误读
- [ ] QEMU 验证：正确密码登录成功进桌面；错误密码停留登录界面提示"密码错误"；切换用户后重新登录为全新桌面无残留
- [ ] QEMU 验证：切换深色/浅色主题登录界面配色同步更新；8bpp 与 LFB 布局一致仅质感降级
- [ ] QEMU 验证：登录界面静置无重绘；控制面板"切换用户"/"锁定"进入同一登录界面
- **变更文件**：无（验证任务）
- **依赖任务**：T5.6
- **兼容性约束**：全量回归检查 + user_verify 鉴权回归
- **验收标准**：编译通过 + 单测全绿 + 登录界面图形化 + 鉴权不变 + 掩码安全
- **优先级**：高 | **预估复杂度**：低

---

## 6. 失败单测修复

**写作指导**：本组修复两个既有失败单测，确保全量单测回归全绿。独立于 5 阶段，可并行执行，但须在最终回归验证前完成。

### 6.1 T6.1 修复 test_layout_parse.test_overlap_detects_collision

- [ ] 定位失败单测 `test_layout_parse.test_overlap_detects_collision` 的测试源文件与被测函数
- [ ] 分析失败原因（布局解析重叠检测碰撞的逻辑缺陷），修复被测函数或测试用例期望
- [ ] 确认修复后该单测通过，且不引入其他单测回归
- **变更文件**：待定位（布局解析相关源文件或测试文件）
- **依赖任务**：无（可与阶段 1~5 并行）
- **兼容性约束**：不触及 app_t 契约；不破坏其他单测
- **验收标准**：`python first/tools/fsos.py verify --timeout 25 --no-gdb` 中 `test_overlap_detects_collision` 通过
- **优先级**：高 | **预估复杂度**：中（需分析失败根因）

### 6.2 T6.2 修复 test_power_actions.test_wallpaper_header_is_edge_clean

- [ ] 定位失败单测 `test_power_actions.test_wallpaper_header_is_edge_clean` 的测试源文件与被测函数
- [ ] 分析失败原因（电源操作/壁纸头部边界清理逻辑缺陷），修复被测函数或测试用例期望
- [ ] 确认修复后该单测通过，且不引入其他单测回归
- **变更文件**：待定位（电源操作/壁纸相关源文件或测试文件）
- **依赖任务**：无（可与阶段 1~5 并行）
- **兼容性约束**：不触及 app_t 契约；不破坏其他单测
- **验收标准**：`python first/tools/fsos.py verify --timeout 25 --no-gdb` 中 `test_wallpaper_header_is_edge_clean` 通过
- **优先级**：高 | **预估复杂度**：中（需分析失败根因）

---

## 7. 集成与最终回归验证

**写作指导**：本组在所有阶段与单测修复完成后执行全量回归与端到端验证，确保交付质量。

### 7.1 T7.1 全量构建与单测回归验证

- [ ] 执行 `python first/tools/fsos.py build` 确认编译通过
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 确认全量单测全绿（含 T6.1/T6.2 修复项）
- [ ] 确认无回归：既有功能与改造前一致，构建流程可用
- **变更文件**：无（验证任务）
- **依赖任务**：T5.7、T6.1、T6.2
- **兼容性约束**：全量回归检查
- **验收标准**：编译通过 + 全量单测全绿
- **优先级**：高 | **预估复杂度**：低

### 7.2 T7.2 QEMU 端到端视觉与交互验证

- [ ] QEMU 验证：桌面整体视觉对齐概念图基准（面板底色 `#1e1e2e`、强调蓝 `#4a9eff`、圆角 12~16px、间距网格、毛玻璃质感）
- [ ] QEMU 验证：顶栏全宽左标识右托盘、Dock 居中悬浮图标不重复运行指示、控制面板默认展开用户卡精简 Toggle 联动
- [ ] QEMU 验证：窗口开/关/最小化/还原动画流畅不阻塞；背景窗口弱化；事件有序分发；回调异常隔离
- [ ] QEMU 验证：DevStudio 运行 `.py`/`.c`/`.java` 界面保持图形化、输出回填、状态可感知；设置项联动主题/动画
- [ ] QEMU 验证：登录界面图形化、卡片自适应、键盘/鼠标可操作、密码掩码反馈、品牌标识、鉴权不变
- [ ] QEMU 验证：8bpp 与 LFB/GOP 两路径布局与交互一致，仅质感降级；640x480 与 1920x1080 下布局合理
- [ ] QEMU 验证：切换用户/注销/锁定后重新登录为全新会话无残留；电源操作显式触发不误触
- [ ] 确认 29 项差距 G01~G29 全部修复
- **变更文件**：无（验证任务）
- **依赖任务**：T7.1
- **兼容性约束**：全量端到端回归检查
- **验收标准**：视觉对齐概念图 + 交互正常 + 编译器可用 + 登录界面图形化 + 鉴权不变 + 29 项差距全部修复
- **优先级**：高 | **预估复杂度**：低

---

## 8. 交付确认

### 8.1 T8.1 变更范围与文档确认

- [ ] 确认变更文件清单：`theme.c`/`theme_api.h`/`gui.c`/`shell.c`/`sidebar.c`/`taskbar.c`/`window.c`/`window.h`/`wm.c`/`event_queue.c`/`event_queue.h`/`compositor.c`/`compositor.h`/`devstudio.c`/`lang.c`/`mp_entry.c`/`app.c`/`gfx.h`/`gfx.c` 及单测修复文件
- [ ] 确认未修改：构建脚本（`first/tools/fsos.py`）、`CMakeLists.txt`（不新增源文件）、内核/文件系统/语言运行时执行语义、`user_verify` 鉴权
- [ ] 确认 app_t 回调契约（draw/on_key/on_mouse/on_tick/on_rmouse）签名不变
- [ ] 确认 theme.h 宏未在数组大小/switch-case 等编译期常量上下文误用
- [ ] 确认 5 阶段均可独立回滚（阶段 1~2 git revert、阶段 3 LEGACY_EVENT_LOOP、阶段 4 保留 mp_fsos_run 旧实现、阶段 5 screen_login_legacy）
- **变更文件**：无（确认任务）
- **依赖任务**：T7.2
- **兼容性约束**：交付确认
- **验收标准**：变更范围、兼容性红线、回滚策略均确认无误
- **优先级**：高 | **预估复杂度**：低

---

> **任务规划总结**：
> - 主任务组 8 个（阶段 1~5 + 失败单测修复 + 集成验证 + 交付确认），子任务 39 个
> - 阶段任务分布：阶段 1（8 任务）、阶段 2（7 任务）、阶段 3（7 任务）、阶段 4（5 任务）、阶段 5（7 任务）、失败单测修复（2 任务）、集成验证（2 任务）、交付确认（1 任务）
> - 覆盖 spec 5.1~5.10 全部能力模块、29 项视觉差距 G01~G29、2 项失败单测
> - 兼容性红线：app_t 回调契约不变、user_verify 鉴权不变、密码掩码不变、构建流程可用、theme.h 宏不在编译期常量上下文误用
> - 5 阶段均可独立编译验证与回滚
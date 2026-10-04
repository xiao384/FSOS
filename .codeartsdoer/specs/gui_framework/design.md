# FSOS GUI Framework 全面升级技术设计文档

> **特性名称**：gui_framework
> **设计依据**：`.codeartsdoer/specs/gui_framework/spec.md`（858 行需求规格）
> **设计参考方向**：现代 Windows 11 / Fluent Design 风格，保持 FSOS 自身设计身份
> **关键约束**：不破坏 app_t 回调契约；裸机性能优先；复用 ui_polish/modern_ui/hires；深色主题优先；分阶段可独立验证

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 窗口创建/销毁/聚焦/z 序 | app_t 数组 + g_maxz/g_focus + win_hit 命中判定 | `first/user/wm.c:52-69, 615-630, 1180-1190` | 75% |
| 窗口最小化/最大化/还原 | minimized/maximized/ox/oy/ow/oh 字段 + 标题栏按钮命中 | `first/user/wm.c:53-58, 1191-1217` | 75% |
| 标题栏拖动 | g_drag/g_dox/g_doy + 边界钳制 | `first/user/wm.c:121-123, 1118-1129, 1205-1214` | 75% |
| 统一窗口视觉（圆角/标题栏/系统按钮/阴影） | draw_window + RADIUS_WINDOW/SHADOW_OFF/COL_UI_TITLE_SOFT | `first/user/wm.c:528-580, theme.h:21,57-60` | 50% |
| 圆角命中测试 | round_rect_hit 四角圆弧判定 | `first/user/wm.c:586-613` | 100% |
| 桌面壁纸 | draw_wallpaper + aurora_wallpaper 位图 + DAC 注入 | `first/user/wm.c:930-967, aurora_wallpaper.h` | 75% |
| 桌面图标（选中/双击启动/右键菜单） | g_icons/g_sel_icon/icon_hit + 双击时间判定 | `first/user/wm.c:174-187, 859-871, 1219-1236` | 75% |
| 任务栏（开始入口/运行中应用/时钟） | draw_taskbar + g_start_open + RTC HH:MM | `first/user/wm.c:872-925, 482-520` | 50% |
| 开始菜单（网格/启动/收起） | g_start[13] + draw_start_menu + sm_item_rect | `first/user/wm.c:156-171, 794-831` | 50% |
| 上下文菜单 | g_ctx[8] + ctx_hit/ctx_execute/draw_context_menu | `first/user/wm.c:139-149, 995-1035` | 75% |
| 脏帧跳绘（空闲零绘制） | dirty 判定（鼠标/键盘/tip/on_tick/RTC 变化） | `first/user/wm.c:1264-1289` | 50% |
| 双缓冲合成上屏 | gfx_flip() 翻页 | `first/kernel/drivers/gfx.h:74, wm.c:1307` | 100% |
| AA 圆角/渐变/混色原语 | gfx_fill_round_rgb_aa/gfx_gradient_v_rgb/gfx_alpha_over_rgb | `first/kernel/drivers/gfx.h:63-72` | 100% |
| 编译期视觉参数集中 | theme.h（RADIUS_*/GRID_*/SHADOW_*/ICN_*/LUM_*） | `first/user/theme.h:1-75` | 50% |
| 分辨率缩放 | THEME_SCALE/THEME_SF + gfx_font_scale() | `first/user/theme.h:12-16, gfx.h:25` | 75% |
| 调色板（基础+扩展柔和色） | COL_*(0..31) + COL_UI_*(160..165) | `first/kernel/drivers/vga.h:25-53` | 75% |
| 图标渲染（磁盘+内嵌回退） | icon_draw/icon_draw_builtin/icon_render | `first/user/icon.h:26-37, icon.c` | 75% |
| 中英文混排文本 | cjk_text/cjk_text_w/cjk_text_ellipsis | `first/user/cjk.h, cjk.c` | 75% |
| 应用回调契约 | app_t（draw/on_key/on_mouse/on_tick/on_rmouse） | `first/user/wm.c:52-69` | 100% |
| 快捷键（开始/切换/终端/帮助/关闭/注销） | handle_hotkey + hk_* 系列 | `first/user/wm.c:739-750, 717-737` | 75% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 运行时 Theme API | theme.h 编译期 #define | 现有参数在编译期固化，无法运行时切换主题/查询令牌；spec 5.1.3 要求 theme_get_color 等运行时接口 | 新增 theme.c/theme_api.h，内部表驱动令牌存储，theme.h 宏改为委托至运行时查询的兼容层 |
| 深色主题优先 | 当前为浅色任务栏(COL_TASKBAR=29) + 深色标题栏混合 | spec 5.1.2 要求深蓝/蓝黑背景 + 蓝色强调 + 高对比浅色文字；现有任务栏为浅色玻璃替代色 | 扩展调色板新增深色主题色系（COL_THEME_BG/COL_THEME_PANEL/COL_THEME_ACCENT 等），Theme API 默认返回深色令牌集 |
| Dirty Region 局部重绘 | 现有 dirty 判定仅决定"是否重绘"，重绘时仍全屏（wallpaper+icons+所有窗口+taskbar） | spec 4.1.2 要求仅重绘变化区域；现有每帧全量合成 | 新增 dirty_region.c，维护矩形脏区域列表，合成阶段仅遍历脏区域内的元素 |
| 窗口缩放（Resize） | 现有仅支持最大化/还原，无边缘拖动缩放 | spec 5.2.1.7 要求边缘/角落手柄拖动缩放，不小于最小尺寸 | 扩展 win_hit 增加 resize 手柄命中（HT_RESIZE_L/R/T/B/TL/TR/BL/BR），主循环增加 resize 拖动分支 |
| 任务栏居中布局 | 现有任务栏从左(sbx=6)开始顺序排列 | spec 5.4.1.1 要求 Windows 11 风格居中布局 [Start][Search][Apps]...[Net][Vol][Clock] | 重构 draw_taskbar 为居中计算起始 x，分区绘制 |
| 任务栏半透明/亚克力 | 现有为 COL_TASKBAR 纯色圆角 | spec 5.4.1.2 要求半透明/亚克力质感（LFB 路径） | 扩展 gfx_alpha_over_rgb 用于任务栏背景合成，8bpp 降级为纯色 |
| 开始菜单结构分区 | 现有为 3x3/4x3 简单网格 | spec 5.5.1.1 要求搜索区/固定应用/推荐文件/用户区/电源区分区 | 重构 draw_start_menu 为分区布局，新增搜索过滤逻辑 |
| 开始菜单展开/收起动画 | 现有为即时切换(g_start_open 翻转) | spec 5.5.1.8 要求 100~250ms 动画，可关闭 | 新增 animation.c，开始菜单展开/收起注册动画实例 |
| 控件状态机（5 态） | 现有按钮/文本框仅 focused/非 focused 二态 | spec 5.7.1.2 要求 NORMAL/HOVER/PRESSED/FOCUSED/DISABLED 五态 | 新增 control.c/control.h，统一定义 control_t + state 机，gui.c 旧控件委托至新控件 |
| 键盘导航（Tab/方向键） | 现有仅 Alt+Tab 窗口切换(cycle_focus) | spec 5.7.1.4 要求控件间 Tab/Shift+Tab 焦点移动 | 新增焦点管理器（focus_manager.c），维护控件焦点链 |
| Alt+Tab 窗口切换 | 现有 cycle_focus(dir) 但无视觉预览 | spec 5.10.1.3 要求循环切换 + 松开 Alt 确认 | 扩展 cycle_focus 增加 Alt 键状态跟踪与切换预览 overlay |
| 事件队列 | 现有直接在主循环内同步处理 kb_poll/mouse 状态 | spec 5.10.1.5 要求 GUIEventQueue 有序缓冲分发 | 新增 event_queue.c，主循环改为从队列消费事件 |
| wm.c 模块拆分 | 1317 行单文件含全部 GUI 逻辑 | spec 可维护性要求按功能拆分；现有全局状态(g_app/g_focus/g_drag 等)耦合严重 | 拆分为 window.c/desktop.c/taskbar.c/startmenu.c/context_menu.c/input.c/compositor.c，wm.c 保留为兼容入口 |
| 应用异常隔离 | 现有直接调用 a->draw/on_key，异常会崩溃整个桌面 | spec 4.2.4 要求单个应用回调异常不导致桌面崩溃 | 新增回调安全包装层（safe_callback.c），setjmp/longjmp 或返回值检查隔离 |

### 1.1.3 需要新增的功能或接口

**Theme API 模块（Phase 2）**
- `theme_init(display_mode)`：按显示模式初始化主题令牌表
- `theme_get_color(token_id) -> uint32_t`：查询颜色令牌（返回 0xRRGGBB 或调色板索引）
- `theme_get_font(token_id) -> font_spec_t`：查询字体规格
- `theme_get_radius(token_id) -> int`：查询圆角半径
- `theme_get_padding(token_id) -> int`：查询间距
- `theme_get_accent() -> uint32_t`：查询强调色
- `theme_set_mode(dark/light)`：切换深色/浅色主题
- 依赖：gfx.h（gfx_is_lfb/gfx_font_scale）、vga.h（COL_* 调色板）

**Window Manager 模块（Phase 3）**
- `wm_create_window(app_t* app) -> int`：创建窗口返回 window_id
- `wm_destroy_window(int id)`：销毁窗口
- `wm_focus_window(int id)`：聚焦窗口
- `wm_resize_window(int id, int w, int h)`：缩放窗口
- `wm_get_workarea() -> rect_t`：获取工作区（排除任务栏）
- `wm_hit_test(int mx, int my) -> hit_result_t`：命中测试
- 依赖：theme_api.h、gfx.h、app_t 契约

**Compositor / Dirty Region 模块（Phase 3）**
- `compositor_init(void)`：初始化合成器
- `compositor_invalidate(rect_t region)`：标记区域脏
- `compositor_invalidate_all(void)`：全屏标记脏
- `compositor_compose(void)`：合成脏区域至后台缓冲
- `compositor_flip(void)`：翻页上屏
- `compositor_get_dirty_regions() -> rect_list_t`：获取当前脏区域列表
- 依赖：gfx.h（双缓冲原语）

**Desktop Shell 模块（Phase 4）**
- `desktop_init(void)`：初始化桌面外壳
- `desktop_draw_wallpaper(void)`：绘制壁纸
- `desktop_draw_icons(void)`：绘制桌面图标
- `desktop_icon_hit(int mx, int my) -> int`：图标命中
- `desktop_context_menu(int mx, int my)`：弹出桌面右键菜单
- 依赖：theme_api.h、compositor.h、aurora_wallpaper.h

**Taskbar 模块（Phase 5）**
- `taskbar_init(void)`：初始化任务栏
- `taskbar_draw(void)`：绘制任务栏
- `taskbar_hit(int mx, int my) -> taskbar_hit_t`：任务栏命中
- `taskbar_add_window(int window_id, const char* name)`：添加运行中应用
- `taskbar_remove_window(int window_id)`：移除应用
- `taskbar_update_focus(int window_id)`：更新焦点高亮
- 依赖：theme_api.h、compositor.h、wm.h（窗口状态查询）

**Start Menu 模块（Phase 6）**
- `startmenu_init(void)`：初始化开始菜单
- `startmenu_open(void)` / `startmenu_close(void)`：展开/收起
- `startmenu_draw(void)`：绘制
- `startmenu_hit(int mx, int my) -> startmenu_hit_t`：命中
- `startmenu_search(const char* query)`：搜索过滤
- 依赖：theme_api.h、compositor.h、animation.h

**Animation System 模块（Phase 7）**
- `anim_init(void)`：初始化动画系统
- `anim_create(anim_type_t type, rect_t target, int duration_ms) -> anim_id_t`：创建动画
- `anim_tick(void)`：每帧推进所有活跃动画
- `anim_cancel(anim_id_t id)`：取消动画
- `anim_set_enabled(int enabled)`：全局开关
- `anim_is_active() -> int`：是否有活跃动画
- 依赖：compositor.h（标记脏区域）、PIT 时基

**Control System 模块（Phase 8）**
- `control_create(control_type_t type, rect_t bounds, control_style_t* style) -> control_t*`：创建控件
- `control_destroy(control_t* c)`：销毁
- `control_set_state(control_t* c, control_state_t s)`：设置状态
- `control_handle_event(control_t* c, gui_event_t* e) -> int`：处理事件
- `control_draw(control_t* c)`：绘制
- `control_set_enabled(control_t* c, int enabled)`：启用/禁用
- 14 种控件类型：Button/Label/TextBox/TextArea/CheckBox/RadioButton/List/TreeView/Tab/ScrollBar/Menu/ContextMenu/Dialog/Panel
- 依赖：theme_api.h、gfx.h、event_queue.h

**Input System / Event Queue 模块**
- `event_queue_init(void)`：初始化事件队列
- `event_queue_push(gui_event_t e)`：入队
- `event_queue_pop(gui_event_t* e) -> int`：出队
- `event_queue_dispatch(void)`：分发至目标元素（按优先级：上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面）
- 依赖：kb.h、mouse.h

**兼容层模块**
- `compat_theme_macro_to_api(void)`：theme.h 宏 → Theme API 委托
- `compat_gui_to_control(void)`：gui.c 旧控件 → 新控件系统委托
- `compat_wm_entry(void)`：wm_demo_run 旧入口 → 新模块编排
- 依赖：所有新模块 + 旧 API 签名

## 1.2 存量功能详细分析

### 1.2.1 app_t 回调契约（`wm.c:52-69`）

**接口契约**：
- `draw(int x, int y, int w, int h)`：绘制客户区内容，参数为客户区屏幕坐标与尺寸
- `on_key(int k) -> int`：处理键盘事件，返回 1 表示已消费（阻止全局快捷键）
- `on_mouse(int x, int y, int ldown) -> int`：处理鼠标事件，参数为屏幕坐标与左键按下边沿
- `on_tick(void) -> int`：周期回调，返回 1 表示需要重绘（光标闪烁等）
- `on_rmouse(int mx, int my) -> int`：处理右键按下边沿

**业务规则**：
- 窗口管理器在命中客户区时转发鼠标/键盘事件至焦点窗口回调
- on_key 返回 1 时不再走全局快捷键（如编辑器内 ESC 是"返回文件列表"而非退出桌面）
- on_tick 返回 1 时触发脏帧重绘

**约束**：
- 回调在窗口管理器主循环内同步调用，异常会崩溃整个桌面（spec 4.2.4 要求隔离）
- 回调签名固定，既有 8 个应用（关于/用户/时钟/设置/开发/编辑器/文件管理器/磁盘工具）依赖此契约
- **本特性必须保持此契约不变**，新窗口管理器通过兼容层调用既有回调

### 1.2.2 脏帧判定逻辑（`wm.c:1264-1289`）

**接口契约**：
- 输入：鼠标状态(m)、上一帧状态(prev)、键盘事件(k)、tip 状态、焦点窗口 on_tick 返回值、RTC 时间
- 输出：dirty 标志（1=需要重绘，0=跳帧）

**业务规则**：
- 首帧(s_first=1)强制 dirty
- 鼠标坐标/按键状态变化 → dirty
- 键盘事件(k!=0) → dirty
- tip 可见性变化 → dirty
- 焦点窗口 on_tick 返回 1 → dirty
- 上下文菜单打开(g_ctx_open) → dirty
- 强制重绘标志(g_force_redraw) → dirty
- RTC 时间变化（秒级或分钟级） → dirty

**约束**：
- 现有判定仅决定"是否重绘"，重绘时仍全屏合成（wallpaper + icons + 所有窗口 + taskbar + start_menu + help + ctx_menu + cursor）
- **本特性需扩展为区域级脏判定**：每个元素（窗口/任务栏/菜单）独立维护脏区域，合成阶段仅遍历脏区域

### 1.2.3 窗口视觉规范（`wm.c:528-580`，`theme.h`）

**接口契约**：
- 圆角：RADIUS_WINDOW（4*THEME_SF），最大化时退化为 0
- 阴影：聚焦 SHADOW_OFF（2*THEME_SF）强阴影，非聚焦 1px 弱阴影，最大化无阴影
- 边框：聚焦 COL_ACCENT（蓝色），非聚焦 COL_SHADOW
- 标题栏：聚焦 COL_UI_TITLE_SOFT（深蓝），非聚焦 COL_PANEL（浅蓝灰）
- 系统按钮：macOS 风格左上三色圆点（红/黄/绿），位于 win_btn_x(a, btn) = a->x + 6 + btn*15

**业务规则**：
- 窗口绘制顺序：阴影 → 客户区背景（圆角填充） → 边框（圆角描边） → 标题栏 → 系统按钮 → 客户区内容(a->draw)
- z 序合成：按 zz=0..g_maxz 遍历，z 值匹配的窗口绘制

**约束**：
- 系统按钮为 macOS 风格左上三色点，spec 5.2.1.4 要求统一视觉规范（Windows 11 风格为右上关闭/最大化/最小化）——**需评估是否调整按钮位置，但 app_t 契约不变**
- 圆角命中(round_rect_hit)与绘制几何一致，半径钳制 r = min(r, min(w,h)/4)

### 1.2.4 调色板与视觉参数（`vga.h:25-53`，`theme.h`）

**接口契约**：
- 基础色板 0..31：COL_PANEL(16)/COL_PANEL_HI(17)/COL_TITLEBG(18)/COL_FIELD(20)/COL_WALL_A-F(21-26)/COL_ACCENT(27)/COL_ACCENT_SOFT(28)/COL_TASKBAR(29)/COL_SHADOW(31)
- 扩展柔和色 160..165：COL_UI_SOFT_OK/ERR/WARN/BG_SOFT/TITLE_SOFT/DOCK_HI_SOFT
- 编译期宏：RADIUS_WINDOW/PANEL/CTRL、GRID_UNIT/SM/MD/LG、SHADOW_OFF/COL/FOCUS/NORM、ICN_GRID/RADIUS、LUM_BG/PANEL/TITLE/FOCUS
- 缩放：THEME_SCALE = gfx_font_scale()（1=320x200, 2=640x480, 3=1280x720, 4=1920x1080），THEME_SF = (THEME_SCALE+1)/2

**业务规则**：
- 8bpp 路径使用调色板索引，LFB 路径使用 0xRRGGBB 真彩（gfx_idx_rgb 转换）
- 壁纸 DAC 注入：8bpp 下通过 gfx_set_palette_rgb 注入 aurora 壁纸色与 COL_UI_* 扩展色

**约束**：
- 现有参数全部为编译期 #define，无法运行时切换主题
- **本特性需将参数迁移至运行时 Theme API 表**，theme.h 宏改为委托至 theme_get_* 查询的兼容层
- 调色板索引 0..31 旧语义与 32..159 壁纸扩展占用保持不动，新增深色主题色系需使用空闲索引或 LFB 真彩路径

### 1.2.5 图形驱动双缓冲（`gfx.h`）

**接口契约**：
- 所有绘制写入后台缓冲，gfx_flip() 整屏翻至前台
- 8bpp 路径：gfx_fill_idx/gfx_pixel_idx/gfx_text_idx（调色板索引）
- LFB 路径：gfx_fill_rgb/gfx_pixel_rgb/gfx_text_rgb（真彩）
- AA 原语：gfx_fill_round_rgb_aa/gfx_round_rect_rgb_aa/gfx_disc_aa/gfx_gradient_v_rgb/gfx_alpha_over_rgb
- 模式查询：gfx_is_lfb()、gfx_width()、gfx_height()、gfx_font_scale()

**业务规则**：
- gfx_is_lfb() 决定使用真彩还是索引路径
- gfx_flip() 为唯一上屏接口，保证无闪烁

**约束**：
- 现有为整屏双缓冲（后台缓冲全屏写入 → flip 整屏复制）
- **本特性需扩展为区域级合成**：compositor 仅合成脏区域至后台缓冲，flip 仍整屏翻页（或优化为区域翻页，但需评估驱动支持）
- AA 原语已完备，本特性复用而非重造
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
rectangle "FSOS GUI Framework" as GUI #D6E4FF {
    rectangle "Input System\n(event_queue.c)" as Input
    rectangle "Theme API\n(theme.c)" as Theme
    rectangle "Compositor\n(compositor.c)" as Comp
    rectangle "Window Manager\n(window.c)" as WM
    rectangle "Desktop Shell\n(desktop.c)" as Shell
    rectangle "Taskbar\n(taskbar.c)" as TB
    rectangle "Start Menu\n(startmenu.c)" as SM
    rectangle "Animation\n(animation.c)" as Anim
    rectangle "Control System\n(control.c)" as Ctrl
    rectangle "兼容层\n(compat.c)" as Compat
}

rectangle "内核驱动" as Drv #F0F0F0 {
    rectangle "gfx.c\n(双缓冲/AA原语)" as Gfx
    rectangle "kb.c / mouse.c" as KbMouse
    rectangle "vga.c\n(调色板)" as Vga
}

rectangle "既有应用\n(app_t 契约)" as Apps #F0F0F0
rectangle "既有特性\n(ui_polish/modern_ui/hires)" as Legacy #F0F0F0
rectangle "显示适配器\n(QEMU/物理)" as Display

KbMouse --> Input : 原始事件
Input --> WM : 分发事件
Input --> TB : 分发事件
Input --> SM : 分发事件
Input --> Shell : 分发事件
Input --> Ctrl : 分发事件

Theme --> WM : 令牌查询
Theme --> TB : 令牌查询
Theme --> SM : 令牌查询
Theme --> Ctrl : 令牌查询
Theme --> Shell : 令牌查询

WM --> Comp : 标记脏区域
TB --> Comp : 标记脏区域
SM --> Comp : 标记脏区域
Shell --> Comp : 标记脏区域
Anim --> Comp : 标记动画区域脏
Ctrl --> Comp : 标记控件区域脏

Comp --> Gfx : 合成至后台缓冲
Gfx --> Display : gfx_flip 上屏
Vga --> Theme : 调色板索引
Legacy --> Theme : 复用参数
Apps --> WM : app_t 回调
Compat --> Apps : 旧 API 委托
@enduml
```

**上游调用方**：
- 内核鼠标/键盘驱动（kb.c/mouse.c）→ Input System：原始交互事件
- 既有应用（app_t 回调）→ Window Manager：注册窗口回调

**下游依赖方**：
- Compositor → gfx.c：合成至后台缓冲，gfx_flip 上屏
- Theme API → vga.h：调色板索引查询
- 所有 GUI 模块 → Theme API：令牌查询

**调用频率**：
- 事件分发：每帧（~30 FPS）
- 令牌查询：每次绘制（可缓存）
- 合成：每帧仅脏区域
- gfx_flip：每帧一次

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
skinparam component {
    BackgroundColor #D6E4FF
    BorderColor #4470C4
}

package "GUI Framework 新模块" #EEF3FF {
    component "theme.c\n(Theme API 运行时令牌表)" as ThemeC
    component "compositor.c\n(脏区域合成)" as CompC
    component "window.c\n(窗口生命周期/状态机)" as WinC
    component "desktop.c\n(壁纸/桌面图标/右键菜单)" as DeskC
    component "taskbar.c\n(居中布局/运行中应用/时钟)" as TaskC
    component "startmenu.c\n(分区/搜索/键盘导航)" as StartC
    component "animation.c\n(动画实例/插值/不阻塞)" as AnimC
    component "control.c\n(14控件/5态状态机)" as CtrlC
    component "event_queue.c\n(事件缓冲/优先级分发)" as EventC
    component "focus_manager.c\n(Tab焦点链)" as FocusC
    component "safe_callback.c\n(异常隔离)" as SafeC
    component "compat.c\n(旧API→新API委托)" as CompatC
}

package "既有模块(保留)" #F0F0F0 {
    component "wm.c\n(兼容入口/主循环编排)" as WmC
    component "gui.c\n(旧控件→新控件委托)" as GuiC
    component "icon.c" as IconC
    component "cjk.c" as CjkC
    component "theme.h\n(宏→Theme API兼容)" as ThemeH
}

package "内核驱动(不改)" #FFF0F0 {
    component "gfx.c" as GfxC
    component "vga.c" as VgaC
    component "kb.c / mouse.c" as KbC
}

ThemeH ..> ThemeC : 宏委托
GuiC ..> CtrlC : 控件委托
WmC ..> WinC : 窗口管理委托
WmC ..> DeskC : 桌面委托
WmC ..> TaskC : 任务栏委托
WmC ..> StartC : 开始菜单委托
WmC ..> CompC : 合成委托
WmC ..> EventC : 事件分发委托

WinC --> ThemeC
WinC --> CompC
WinC --> SafeC
DeskC --> ThemeC
DeskC --> CompC
TaskC --> ThemeC
TaskC --> CompC
TaskC --> WinC
StartC --> ThemeC
StartC --> CompC
StartC --> AnimC
AnimC --> CompC
CtrlC --> ThemeC
CtrlC --> CompC
CtrlC --> FocusC
EventC --> FocusC
CompatC --> ThemeC
CompatC --> CtrlC

WinC --> GfxC
CompC --> GfxC
ThemeC --> VgaC
EventC --> KbC
@enduml
```

**模块划分及职责**：

| 模块 | 职责 | 新增/拆分 | 依赖 |
|------|------|----------|------|
| theme.c | 运行时设计令牌表（颜色/字体/圆角/间距/阴影/动画/图标），深色/浅色主题切换 | 新增 | vga.h, gfx.h |
| compositor.c | 脏区域列表管理、区域级合成至后台缓冲、flip 上屏 | 新增 | gfx.h |
| window.c | 窗口生命周期（创建/销毁/移动/缩放/最小化/最大化/还原/聚焦）、z 序、命中测试、状态机 | 从 wm.c 拆分 | theme, compositor, safe_callback |
| desktop.c | 壁纸绘制、桌面图标管理（选中/双击/右键）、桌面上下文菜单 | 从 wm.c 拆分 | theme, compositor |
| taskbar.c | 居中布局、开始入口、运行中应用列表、系统状态区、时钟、半透明背景 | 从 wm.c 拆分 | theme, compositor, window |
| startmenu.c | 分区布局（搜索/固定应用/推荐/用户/电源）、搜索过滤、键盘导航、展开/收起动画 | 从 wm.c 拆分 | theme, compositor, animation |
| animation.c | 动画实例管理、插值（线性/缓动）、每帧推进、全局开关、不阻塞 | 新增 | compositor |
| control.c | 14 种控件统一实现、5 态状态机、事件处理、绘制 | 新增 | theme, compositor, focus_manager |
| event_queue.c | 事件缓冲队列、优先级分发（菜单>任务栏>窗口>桌面） | 新增 | kb.h, mouse.h |
| focus_manager.c | 控件焦点链（Tab/Shift+Tab）、窗口焦点（Alt+Tab） | 新增 | - |
| safe_callback.c | 应用回调异常隔离（setjmp/longjmp 或返回值检查） | 新增 | - |
| compat.c | 旧 API → 新 API 委托层（theme.h 宏、gui.c 控件、wm.c 入口） | 新增 | 所有新模块 |

**配置项及取值策略**：
- 主题模式：默认深色（THEME_MODE_DARK），可切换浅色
- 动画开关：默认开启（ANIM_ENABLED），可关闭
- 脏区域合并阈值：相邻区域间距 ≤ 20px 合并（避免过多小区域）
- 窗口数量上限：MAXAPP=8（保持现有），可配置
- 最小窗口尺寸：MIN_WIN_W=120, MIN_WIN_H=80（保证标题栏可操作）

### 2.1.3 实现设计文档

#### 2.1.3.1 窗口状态机

```plantuml
@startuml
skinparam state {
    BackgroundColor #D6E4FF
    BorderColor #4470C4
}

[*] --> NORMAL : wm_create_window

NORMAL --> FOCUSED : 被点击/Alt+Tab
FOCUSED --> NORMAL : 失去焦点
NORMAL --> MINIMIZED : 点击最小化按钮/任务栏切换
FOCUSED --> MINIMIZED : 点击最小化按钮/任务栏切换
MINIMIZED --> FOCUSED : 任务栏点击/Alt+Tab
NORMAL --> MAXIMIZED : 点击最大化按钮/双击标题栏
FOCUSED --> MAXIMIZED : 点击最大化按钮/双击标题栏
MAXIMIZED --> FOCUSED : 点击还原按钮/双击标题栏/拖动标题栏
MAXIMIZED --> MINIMIZED : 点击最小化按钮
MINIMIZED --> MAXIMIZED : 任务栏点击(原为最大化)

NORMAL --> [*] : wm_destroy_window
FOCUSED --> [*] : wm_destroy_window
MINIMIZED --> [*] : wm_destroy_window
MAXIMIZED --> [*] : wm_destroy_window

note right of MAXIMIZED
  最大化时：
  - 圆角退化为直角
  - 无阴影
  - 填满工作区（排除任务栏）
  - 拖动标题栏先还原
end note

note left of MINIMIZED
  最小化时：
  - 不绘制窗口
  - 任务栏保留入口
  - 不接收键盘事件
end note
@enduml
```

#### 2.1.3.2 控件状态机

```plantuml
@startuml
skinparam state {
    BackgroundColor #EEF3FF
    BorderColor #4470C4
}

[*] --> NORMAL : control_create

NORMAL --> HOVER : 鼠标移入
HOVER --> NORMAL : 鼠标移出
HOVER --> PRESSED : 鼠标按下
PRESSED --> HOVER : 鼠标释放(仍在控件内)
PRESSED --> NORMAL : 鼠标释放(移出控件)
NORMAL --> FOCUSED : Tab/点击
FOCUSED --> HOVER : 鼠标移入
FOCUSED --> PRESSED : 鼠标按下/Enter/Space
HOVER --> FOCUSED : 鼠标移出(仍持焦点)
PRESSED --> FOCUSED : 鼠标释放(仍持焦点)

NORMAL --> DISABLED : control_set_enabled(0)
HOVER --> DISABLED : control_set_enabled(0)
PRESSED --> DISABLED : control_set_enabled(0)
FOCUSED --> DISABLED : control_set_enabled(0)
DISABLED --> NORMAL : control_set_enabled(1)

note right of DISABLED
  禁用态：
  - 不响应任何交互
  - 降低对比度视觉
  - 灰色调色
end note

note left of FOCUSED
  聚焦态：
  - 键盘可达
  - 焦点边框高亮
  - Enter/Space 激活
end note
@enduml
```

#### 2.1.3.3 事件分发流程

```plantuml
@startuml
skinparam activity {
    BackgroundColor #D6E4FF
    BorderColor #4470C4
}

start
:kb_poll / mouse_poll;
:event_queue_push(原始事件);

if (事件队列非空?) then (是)
  :event_queue_pop;
  
  if (上下文菜单打开?) then (是)
    :转发至上下文菜单;
    if (菜单消费事件?) then (是)
      stop
    endif
  endif
  
  if (开始菜单打开?) then (是)
    :转发至开始菜单;
    if (菜单消费事件?) then (是)
      stop
    endif
  endif
  
  if (鼠标在任务栏区域?) then (是)
    :转发至任务栏;
    if (任务栏消费事件?) then (是)
      stop
    endif
  endif
  
  if (鼠标命中窗口?) then (是)
    :命中测试(win_hit);
    if (命中系统按钮/标题栏?) then (是)
      :窗口管理器处理;
    else (否)
      :转发至窗口客户区(app_t.on_mouse);
    endif
    stop
  endif
  
  if (鼠标命中桌面图标?) then (是)
    :桌面图标处理(选中/双击);
  else (否)
    :桌面空白处理(清除选中/右键菜单);
  endif
else (否)
  :空闲帧跳绘;
endif
stop
@enduml
```

#### 2.1.3.4 Dirty Region 合成流程

```plantuml
@startuml
skinparam activity {
    BackgroundColor #EEF3FF
    BorderColor #4470C4
}

start
:每帧开始;

if (有活跃动画?) then (是)
  :anim_tick 推进;
  :动画涉及区域 → compositor_invalidate;
endif

if (焦点窗口 on_tick 返回 1?) then (是)
  :窗口区域 → compositor_invalidate;
endif

if (鼠标移动?) then (是)
  :光标新旧位置 → compositor_invalidate;
endif

if (RTC 时间变化?) then (是)
  :任务栏时钟区域 → compositor_invalidate;
endif

:获取脏区域列表;
if (脏区域列表为空?) then (是)
  :跳帧(零绘制);
  stop
endif

:合并相邻脏区域(间距≤20px);

repeat :遍历每个脏区域
  :确定区域内涉及的元素;
  if (区域与壁纸重叠?) then (是)
    :绘制壁纸(仅该区域);
  endif
  if (区域与桌面图标重叠?) then (是)
    :绘制图标(仅该区域);
  endif
  if (区域与窗口重叠?) then (是)
    :按 z 序绘制窗口(仅该区域);
  endif
  if (区域与任务栏重叠?) then (是)
    :绘制任务栏(仅该区域);
  endif
  if (区域与开始菜单重叠?) then (是)
    :绘制开始菜单(仅该区域);
  endif
  if (区域与光标重叠?) then (是)
    :绘制光标(仅该区域);
  endif
repeat while (更多脏区域?)
:gfx_flip 翻页上屏;
stop
@enduml
```

## 2.2 接口设计

### 2.2.1 总体设计

**接口分类依据**：按 GUI 子系统职责划分为 8 类接口——主题查询、窗口管理、合成、桌面、任务栏、开始菜单、动画、控件。每类接口独立头文件，低耦合。

**接口变更策略**：
- 新增接口：新模块头文件（theme_api.h, compositor.h, window.h, desktop.h, taskbar.h, startmenu.h, animation.h, control.h, event_queue.h, focus_manager.h, safe_callback.h, compat.h）
- 既有接口：wm.h/gui.h/theme.h 签名保持不变，内部实现委托至新模块（兼容层）
- 废弃接口：无（本特性不删旧 API，通过兼容层共存）

| 接口类别 | 头文件 | 稳定性 | 说明 |
|---------|--------|--------|------|
| Theme API | theme_api.h | 稳定 | 运行时令牌查询，替代 theme.h 编译期宏 |
| 窗口管理 | window.h | 稳定 | 窗口生命周期/状态机/命中 |
| 合成器 | compositor.h | 稳定 | 脏区域管理/合成/翻页 |
| 桌面外壳 | desktop.h（扩展） | 稳定 | 壁纸/图标/右键菜单 |
| 任务栏 | taskbar.h | 稳定 | 居中布局/运行中应用/时钟 |
| 开始菜单 | startmenu.h | 稳定 | 分区/搜索/键盘导航 |
| 动画 | animation.h | 稳定 | 动画实例/插值/开关 |
| 控件 | control.h | 稳定 | 14 控件/5 态/事件 |
| 事件队列 | event_queue.h | 稳定 | 缓冲/优先级分发 |
| 焦点管理 | focus_manager.h | 稳定 | Tab 焦点链/Alt+Tab |
| 异常隔离 | safe_callback.h | 实验 | 回调安全包装 |
| 兼容层 | compat.h | 内部 | 旧 API 委托 |

### 2.2.2 接口清单

#### Theme API（theme_api.h）

```c
// 令牌类别
typedef enum {
    TOKEN_COLOR, TOKEN_FONT, TOKEN_FONT_SIZE, TOKEN_RADIUS,
    TOKEN_BORDER, TOKEN_SHADOW, TOKEN_PADDING, TOKEN_MARGIN,
    TOKEN_ANIM_DURATION, TOKEN_ICON_SIZE
} token_category_t;

// 主题模式
typedef enum { THEME_MODE_DARK, THEME_MODE_LIGHT } theme_mode_t;

// 颜色令牌 ID（深色/浅色各一套）
typedef enum {
    COLOR_BG, COLOR_BG_PANEL, COLOR_BG_TITLE, COLOR_BG_INPUT,
    COLOR_FG, COLOR_FG_SECONDARY, COLOR_FG_DISABLED,
    COLOR_ACCENT, COLOR_ACCENT_SOFT, COLOR_ACCENT_HOVER,
    COLOR_BORDER, COLOR_BORDER_FOCUS, COLOR_SHADOW,
    COLOR_TASKBAR_BG, COLOR_TASKBAR_HOVER, COLOR_TASKBAR_ACTIVE,
    COLOR_MENU_BG, COLOR_MENU_HOVER,
    COLOR_DANGER, COLOR_WARNING, COLOR_SUCCESS,
    COLOR_COUNT
} color_token_t;

// 字体令牌 ID
typedef enum {
    FONT_CJK, FONT_ASCII, FONT_TITLE, FONT_BODY, FONT_SMALL
} font_token_t;

// 圆角令牌 ID
typedef enum {
    RADIUS_WINDOW_T, RADIUS_PANEL_T, RADIUS_CTRL_T, RADIUS_MENU_T
} radius_token_t;

// 初始化（按当前显示模式）
void theme_init(int is_lfb, int scale);

// 查询接口
uint32_t theme_get_color(color_token_t id);    // 返回 0xRRGGBB
int       theme_get_font_w(font_token_t id);   // 返回字体宽
int       theme_get_font_h(font_token_t id);   // 返回字体高
int       theme_get_radius(radius_token_t id); // 返回圆角半径
int       theme_get_padding(int level);        // level: 0=sm,1=md,2=lg
int       theme_get_shadow(int focused);       // 返回阴影偏移
int       theme_get_anim_duration(int type);   // 返回动画时长 ms
uint32_t  theme_get_accent(void);              // 强调色快捷查询

// 主题切换
void      theme_set_mode(theme_mode_t mode);
theme_mode_t theme_get_mode(void);

// 降级查询（8bpp 下返回调色板索引）
uint8_t   theme_get_color_idx(color_token_t id);
```

**业务说明**：Theme API 是所有视觉参数的统一入口，替代 theme.h 编译期宏。内部维护深色/浅色两套令牌表，按显示模式缩放。

**前置条件**：gfx_init 已完成，显示模式已确定。

**后置条件**：令牌表就绪，所有 theme_get_* 返回有效值。

**异常映射**：未初始化时返回默认安全值（黑色背景/白色前景）。

#### Window Manager（window.h）

```c
typedef enum {
    WIN_NORMAL, WIN_MINIMIZED, WIN_MAXIMIZED, WIN_FOCUSED, WIN_UNFOCUSED
} win_state_t;

typedef enum {
    HIT_NONE, HIT_CLOSE, HIT_MAXIMIZE, HIT_MINIMIZE,
    HIT_TITLE, HIT_CLIENT,
    HIT_RESIZE_L, HIT_RESIZE_R, HIT_RESIZE_T, HIT_RESIZE_B,
    HIT_RESIZE_TL, HIT_RESIZE_TR, HIT_RESIZE_BL, HIT_RESIZE_BR
} hit_kind_t;

typedef struct {
    int id;
    int x, y, w, h;
    int ox, oy, ow, oh;
    int z;
    win_state_t state;
    int open;
    app_t app;  // 既有回调契约
} window_t;

typedef struct {
    int window_id;
    hit_kind_t kind;
} hit_result_t;

// 生命周期
int  wm_create_window(app_t* app);           // 返回 window_id
void wm_destroy_window(int id);
void wm_focus_window(int id);

// 几何操作
void wm_move_window(int id, int x, int y);
void wm_resize_window(int id, int w, int h);
void wm_minimize_window(int id);
void wm_maximize_window(int id);
void wm_restore_window(int id);

// 查询
window_t* wm_get_window(int id);
int  wm_get_focused(void);                   // 返回焦点 window_id
rect_t wm_get_workarea(void);                // 工作区（排除任务栏）

// 命中与绘制
hit_result_t wm_hit_test(int mx, int my);
void wm_draw_window(window_t* win, int focused);
void wm_draw_all(void);                      // 按 z 序绘制所有可见窗口

// Alt+Tab 切换
void wm_cycle_focus(int dir);
```

**业务说明**：窗口管理器负责窗口生命周期、状态机、z 序、命中测试。保持 app_t 回调契约，通过 safe_callback 隔离异常。

**前置条件**：theme_init、compositor_init 已完成。

**后置条件**：窗口状态合法流转，脏区域已标记。

#### Compositor（compositor.h）

```c
typedef struct { int x, y, w, h; } rect_t;

#define DIRTY_REGION_MAX 32

void compositor_init(int screen_w, int screen_h);
void compositor_invalidate(rect_t region);
void compositor_invalidate_all(void);
int  compositor_has_dirty(void);
rect_t* compositor_get_regions(int* count);
void compositor_merge(int max_gap);          // 合并相邻区域
void compositor_clear(void);
void compositor_compose(void);               // 合成脏区域
void compositor_flip(void);                  // 翻页上屏
```

**业务说明**：合成器管理脏区域列表，合成阶段仅遍历脏区域内的元素绘制至后台缓冲，flip 翻页上屏。

#### Animation（animation.h）

```c
typedef enum {
    ANIM_WINDOW_OPEN, ANIM_WINDOW_CLOSE, ANIM_WINDOW_MINIMIZE,
    ANIM_WINDOW_RESTORE, ANIM_STARTMENU_OPEN, ANIM_STARTMENU_CLOSE,
    ANIM_HOVER, ANIM_BUTTON_PRESS
} anim_type_t;

typedef int anim_id_t;

#define ANIM_DURATION_MIN 100
#define ANIM_DURATION_MAX 250

void anim_init(void);
anim_id_t anim_create(anim_type_t type, rect_t target, int duration_ms);
void anim_cancel(anim_id_t id);
void anim_tick(void);                        // 每帧推进
int  anim_is_active(void);
int  anim_get_progress(anim_id_t id);        // 返回 0..1000（定点数）
void anim_set_enabled(int enabled);
int  anim_get_enabled(void);
```

**业务说明**：动画系统管理短动画实例（100~250ms），每帧推进进度并标记目标区域脏，不阻塞系统交互。全局开关可关闭所有动画。

#### Control（control.h）

```c
typedef enum {
    CTRL_BUTTON, CTRL_LABEL, CTRL_TEXTBOX, CTRL_TEXTAREA,
    CTRL_CHECKBOX, CTRL_RADIOBUTTON, CTRL_LIST, CTRL_TREEVIEW,
    CTRL_TAB, CTRL_SCROLLBAR, CTRL_MENU, CTRL_CONTEXTMENU,
    CTRL_DIALOG, CTRL_PANEL
} control_type_t;

typedef enum {
    CTRL_NORMAL, CTRL_HOVER, CTRL_PRESSED, CTRL_FOCUSED, CTRL_DISABLED
} control_state_t;

typedef struct {
    control_type_t type;
    rect_t bounds;
    control_state_t state;
    int enabled;
    int visible;
    int id;
    void* user_data;                          // 应用附加数据
    // 事件回调
    int (*on_event)(struct control_t* c, gui_event_t* e);
} control_t;

control_t* control_create(control_type_t type, rect_t bounds);
void       control_destroy(control_t* c);
void       control_set_state(control_t* c, control_state_t s);
control_state_t control_get_state(control_t* c);
void       control_set_enabled(control_t* c, int enabled);
void       control_set_visible(control_t* c, int visible);
int        control_handle_event(control_t* c, gui_event_t* e);
void       control_draw(control_t* c);
int        control_hit_test(control_t* c, int mx, int my);
```

**业务说明**：控件系统统一提供 14 种控件，每个控件具备 5 态状态机，视觉由 Theme API 令牌驱动，支持键盘可达与鼠标交互。

#### Event Queue（event_queue.h）

```c
typedef enum {
    EV_MOUSE_MOVE, EV_MOUSE_LEFT, EV_MOUSE_RIGHT,
    EV_MOUSE_DOUBLE_CLICK, EV_MOUSE_SCROLL, EV_KEY
} event_type_t;

typedef struct {
    event_type_t type;
    int x, y;           // 鼠标坐标
    int key;            // 键盘扫描码
    int pressed;        // 1=按下边沿, 0=释放
    uint32_t timestamp;
} gui_event_t;

#define EVENT_QUEUE_SIZE 64

void event_queue_init(void);
void event_queue_push(gui_event_t e);
int  event_queue_pop(gui_event_t* e);
void event_queue_dispatch(void);             // 按优先级分发
int  event_queue_count(void);
```

**业务说明**：事件队列缓冲鼠标/键盘事件，按优先级（上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面）分发至目标元素。

#### 兼容层（compat.h）

```c
// theme.h 宏 → Theme API 委托
// 保留 RADIUS_WINDOW/PANEL/CTRL、GRID_*、SHADOW_* 等宏定义，
// 但其值改为调用 theme_get_radius/padding/shadow
void compat_theme_init(void);

// gui.c 旧控件 → 新控件系统委托
// gui_button/gui_textbox/gui_dialog_form 内部改为创建 control_t 并委托
void compat_gui_init(void);

// wm.c 主循环 → 新模块编排
// wm_demo_run 内部改为调用 event_queue_dispatch + compositor_compose
void compat_wm_run(void);
```

## 2.3 数据模型

### 2.3.1 设计目标

1. **支持的业务场景**：多窗口桌面、任务栏切换、开始菜单启动、动画过渡、控件交互、深色/浅色主题、多显示模式（8bpp/LFB/GOP）
2. **性能目标**：脏区域列表 ≤ 32 个区域，合并后通常 ≤ 8 个；动画实例并发 ≤ 16 个；事件队列容量 64
3. **容量目标**：GUI 总内存 8bpp ≤ 2MB，LFB ≤ 8MB（含双缓冲 + 窗口结构 + 主题表 + 控件池 + 动画状态）
4. **兼容策略**：app_t 结构体签名不变，既有 8 个应用零修改运行；theme.h 宏保留但委托至运行时查询

### 2.3.2 模型实现

```plantuml
@startuml
skinparam class {
    BackgroundColor #D6E4FF
    BorderColor #4470C4
}

class ThemeToken {
    +category : token_category_t
    +name : const char*
    +value : uint32_t
    +scale : int
    +fallback : uint32_t
}

class ThemeTable {
    -tokens : ThemeToken[]
    -mode : theme_mode_t
    -is_lfb : int
    -scale : int
    +init(is_lfb, scale) : void
    +get_color(id) : uint32_t
    +get_radius(id) : int
    +set_mode(mode) : void
}

class Window {
    +id : int
    +x : int
    +y : int
    +w : int
    +h : int
    +ox : int
    +oy : int
    +ow : int
    +oh : int
    +z : int
    +state : win_state_t
    +open : int
    +app : app_t
}

class WindowManager {
    -windows : Window[8]
    -maxz : int
    -focus : int
    -drag : int
    +create(app) : int
    +destroy(id) : void
    +focus(id) : void
    +hit_test(mx, my) : hit_result_t
}

class Rect {
    +x : int
    +y : int
    +w : int
    +h : int
}

class Compositor {
    -regions : Rect[32]
    -count : int
    -screen_w : int
    -screen_h : int
    +invalidate(r) : void
    +merge(max_gap) : void
    +compose() : void
    +flip() : void
}

class Control {
    +type : control_type_t
    +bounds : Rect
    +state : control_state_t
    +enabled : int
    +visible : int
    +on_event : callback
}

class Animation {
    +id : anim_id_t
    +type : anim_type_t
    +target : Rect
    +duration : int
    +progress : int
    +active : int
}

class AnimationSystem {
    -animations : Animation[16]
    -enabled : int
    +create(type, target, dur) : anim_id_t
    +tick() : void
    +cancel(id) : void
}

class GUIEvent {
    +type : event_type_t
    +x : int
    +y : int
    +key : int
    +pressed : int
}

class EventQueue {
    -events : GUIEvent[64]
    -head : int
    -tail : int
    +push(e) : void
    +pop(e) : int
    +dispatch() : void
}

ThemeTable --> ThemeToken : contains
WindowManager --> Window : contains 1..8
Compositor --> Rect : contains 0..32
AnimationSystem --> Animation : contains 0..16
EventQueue --> GUIEvent : contains 0..64
Window --> Rect : bounds
Control --> Rect : bounds
Animation --> Rect : target
@enduml
```

**核心领域对象**：

1. **ThemeToken**：设计令牌最小单元，含类别/名称/值/缩放/降级值。ThemeTable 管理深色/浅色两套令牌集。
2. **Window**：窗口领域对象，扩展自 app_t（保持回调契约），增加 id/state 字段。WindowManager 管理最多 8 个窗口。
3. **Rect**：矩形区域，用于脏区域/控件边界/动画目标。Compositor 维护最多 32 个脏区域。
4. **Control**：控件领域对象，14 种类型 × 5 态状态机。每个控件含边界/状态/启用/可见/事件回调。
5. **Animation**：动画实例，含类型/目标区域/时长/进度。AnimationSystem 管理最多 16 个并发动画。
6. **GUIEvent**：GUI 事件，含类型/坐标/按键/时间戳。EventQueue 缓冲最多 64 个事件。

**对象生命周期**：
- ThemeTable：系统启动时创建，全局单例，永不销毁
- Window：wm_create_window 创建，wm_destroy_window 销毁
- Control：control_create 创建，control_destroy 销毁
- Animation：anim_create 创建，动画结束或 anim_cancel 销毁
- Rect：值类型，无生命周期管理

**持久化策略**：本特性为内存图形界面，无持久化需求。主题模式/动画开关等用户偏好可复用既有 sysconf 机制存储。

## 2.4 关键算法

### 2.4.1 Dirty Region 合并算法

```
输入：脏区域列表 regions[]，合并阈值 max_gap
输出：合并后的脏区域列表

1. 按 x 坐标排序 regions
2. for each pair (r[i], r[i+1]):
     if r[i].x + r[i].w + max_gap >= r[i+1].x:  // x 方向相邻
       if r[i].y 与 r[i+1].y 重叠或相邻:
         合并为 min(x), min(y), max(x+w), max(y+h)
3. 重复步骤 2 直到无合并
4. 返回合并后列表
```

**复杂度**：O(n²)，n ≤ 32，可接受。

### 2.4.2 动画插值算法

```
输入：动画类型 type，进度 progress (0..1000)，起止值 v0, v1
输出：当前帧值

1. 线性插值：v = v0 + (v1 - v0) * progress / 1000
2. 缓动函数（ease-out）：
     t = progress / 1000.0
     eased = 1 - (1 - t) * (1 - t)  // 二次 ease-out
     v = v0 + (v1 - v0) * eased
3. 8bpp 降级：复杂动画（缩放+模糊）降级为淡入淡出（仅 alpha 插值）
```

**约束**：所有计算使用定点数（progress 为 0..1000 整数），避免浮点运算。

### 2.4.3 事件优先级分发算法

```
输入：GUI 事件 e
输出：是否被消费

1. if 上下文菜单打开 && 事件在菜单区域:
     return context_menu.handle(e)
2. if 开始菜单打开 && 事件在菜单区域:
     return startmenu.handle(e)
3. if 事件在任务栏区域:
     return taskbar.handle(e)
4. if 事件命中某窗口:
     result = wm.hit_test(e.x, e.y)
     if result.kind == 系统按钮/标题栏:
       return wm.handle(e, result)
     else:
       return window.app.on_mouse(e)  // 转发至应用回调
5. if 事件命中桌面图标:
     return desktop.handle(e)
6. return 0  // 未消费
```

### 2.4.4 回调异常隔离算法

```
输入：应用回调 callback，参数 args
输出：回调返回值，或异常标志

1. 保存当前栈环境（setjmp）
2. 调用 callback(args)
3. if 正常返回:
     return callback 返回值
4. if 异常（longjmp 跳回）:
     标记该窗口为异常状态
     wm_destroy_window(异常窗口)
     compositor_invalidate(窗口区域)
     return 0  // 异常已隔离
```

**约束**：setjmp/longjmp 在裸机 C 环境可用，但需评估 FSOS 内核栈模型支持。若不支持，降级为返回值检查（要求回调返回错误码）。

## 2.5 wm.c 拆分策略

### 2.5.1 拆分原则

1. **保持 app_t 契约**：app_t 结构体定义保留在 wm.h 或迁移至 window.h，签名不变
2. **全局状态封装**：g_app/g_maxz/g_focus/g_drag 等全局变量迁移至 WindowManager 内部
3. **wm.c 保留为兼容入口**：wm_demo_run 保留，内部委托至新模块编排
4. **分阶段拆分**：每个 Phase 拆分对应模块，不一次性全部拆分

### 2.5.2 拆分映射表

| 现有代码位置 | 功能 | 目标模块 | 拆分阶段 |
|-------------|------|---------|---------|
| wm.c:52-69 | app_t 定义 | window.h（保留签名） | Phase 3 |
| wm.c:104-117 | g_app[8] 初始化 | window.c 内部 | Phase 3 |
| wm.c:121-138 | 全局状态(g_focus/g_drag/g_start_open 等) | 各模块内部状态 | Phase 3-6 |
| wm.c:139-149 | g_ctx 上下文菜单数据 | desktop.c | Phase 4 |
| wm.c:156-171 | g_start 开始菜单数据 | startmenu.c | Phase 6 |
| wm.c:174-187 | g_icons 桌面图标数据 | desktop.c | Phase 4 |
| wm.c:192-206 | fill/rect/txt/fill_round/rect_round | gfx 助手层（保留） | - |
| wm.c:232-245 | draw_cursor | compositor.c 或 input.c | Phase 3 |
| wm.c:275-383 | draw_icon | icon.c（已有，保留） | - |
| wm.c:384-477 | d_about/d_users/d_clock/d_settings | 各应用文件（保留） | - |
| wm.c:482-520 | rtc_update | taskbar.c | Phase 5 |
| wm.c:521-630 | win_btn_x/draw_window/round_rect_hit/win_hit | window.c | Phase 3 |
| wm.c:635-656 | launch/wm_launch_app | window.c | Phase 3 |
| wm.c:661-750 | hk_*/handle_hotkey/cycle_focus | input.c + window.c | Phase 3 |
| wm.c:751-779 | draw_help_overlay | desktop.c | Phase 4 |
| wm.c:780-831 | sm_*/draw_start_menu | startmenu.c | Phase 6 |
| wm.c:832-871 | icon_x/icon_y/draw_icons/icon_hit | desktop.c | Phase 4 |
| wm.c:872-925 | draw_taskbar | taskbar.c | Phase 5 |
| wm.c:930-967 | draw_wallpaper | desktop.c | Phase 4 |
| wm.c:970-982 | draw_tip | desktop.c | Phase 4 |
| wm.c:983-1035 | wm_poweroff/wm_reboot/ctx_hit/ctx_execute/draw_context_menu | desktop.c | Phase 4 |
| wm.c:1036-1059 | wm_layout_init | 各模块 init | Phase 3-6 |
| wm.c:1060-1317 | wm_demo_run 主循环 | wm.c（保留，内部委托） | Phase 3-7 |

### 2.5.3 兼容层设计

```c
// wm.c 保留的兼容入口
void wm_demo_run(void) {
    // 初始化新模块
    theme_init(gfx_is_lfb(), gfx_font_scale());
    compositor_init(gfx_width(), gfx_height());
    event_queue_init();
    anim_init();
    // ... 各模块 init
    
    // 主循环（委托至新模块）
    while (1) {
        // 1. 采集原始事件 → event_queue
        event_queue_poll_from_drivers();
        
        // 2. 分发事件（按优先级）
        event_queue_dispatch();
        
        // 3. 推进动画
        anim_tick();
        
        // 4. 合成脏区域
        if (compositor_has_dirty()) {
            compositor_compose();
            compositor_flip();
        }
        
        __asm__ volatile("hlt");
    }
}
```

## 2.6 Theme API 迁移策略

### 2.6.1 从编译期宏到运行时查询

**迁移原则**：theme.h 宏保留（兼容），但值改为委托至 Theme API 运行时查询。

```c
// theme.h 兼容层（迁移后）
#ifndef THEME_H
#define THEME_H

#include "theme_api.h"  // 新增运行时 API

// 旧宏保留，但委托至运行时查询
// 注意：这些宏现在调用函数，不能在 #if 条件中使用
#define RADIUS_WINDOW (theme_get_radius(RADIUS_WINDOW_T))
#define RADIUS_PANEL  (theme_get_radius(RADIUS_PANEL_T))
#define RADIUS_CTRL   (theme_get_radius(RADIUS_CTRL_T))

#define GRID_UNIT  (theme_get_padding(0))
#define GRID_SM    (theme_get_padding(0))
#define GRID_MD    (theme_get_padding(1))
#define GRID_LG    (theme_get_padding(2))

#define SHADOW_OFF (theme_get_shadow(1))
#define SHADOW_COL (theme_get_color_idx(COLOR_SHADOW))

// ... 其余宏类似委托

#endif
```

**迁移风险**：
1. 宏从常量变为函数调用，不能在数组大小/switch-case 等需要常量表达式的场景使用
2. 性能影响：每次查询是一次函数调用（可内联优化）

**缓解**：
1. 保留 THEME_SCALE/THEME_SF 为编译期常量（依赖 gfx_font_scale() 但可缓存）
2. Theme API 内部使用静态表，查询为 O(1) 数组索引
3. 关键路径可缓存查询结果至局部变量

### 2.6.2 深色主题令牌表

```c
// theme.c 内部深色主题令牌表（LFB 路径）
static const uint32_t dark_colors_lfb[COLOR_COUNT] = {
    [COLOR_BG]          = 0x0A1929,  // 深蓝黑背景
    [COLOR_BG_PANEL]    = 0x122B45,  // 略深蓝色面板
    [COLOR_BG_TITLE]    = 0x1A3A5C,  // 标题栏深蓝
    [COLOR_BG_INPUT]    = 0x0D2138,  // 输入框底色
    [COLOR_FG]          = 0xE8F0FC,  // 高对比浅色文字
    [COLOR_FG_SECONDARY]= 0x8BA3C0,  // 次要文字灰蓝
    [COLOR_FG_DISABLED] = 0x4A6B8A,  // 禁用文字暗灰蓝
    [COLOR_ACCENT]      = 0x2B88D8,  // 蓝色强调色
    [COLOR_ACCENT_SOFT] = 0x1E6FB8,  // 柔和蓝
    [COLOR_ACCENT_HOVER]= 0x3A9DE8,  // 悬停亮蓝
    [COLOR_BORDER]      = 0x2A4A6B,  // 边框深蓝灰
    [COLOR_BORDER_FOCUS]= 0x2B88D8,  // 聚焦边框蓝
    [COLOR_SHADOW]      = 0x05101E,  // 阴影近黑
    [COLOR_TASKBAR_BG]  = 0x0F2238,  // 任务栏半透明底色
    [COLOR_TASKBAR_HOVER]= 0x1B3A5C, // 任务栏悬停
    [COLOR_TASKBAR_ACTIVE]= 0x2B88D8,// 任务栏激活
    [COLOR_MENU_BG]     = 0x122B45,  // 菜单背景
    [COLOR_MENU_HOVER]  = 0x1B3A5C,  // 菜单悬停
    [COLOR_DANGER]      = 0xE84545,  // 危险红
    [COLOR_WARNING]     = 0xF0A030,  // 警告橙
    [COLOR_SUCCESS]     = 0x30D870,  // 成功绿
};

// 8bpp 路径降级令牌表（调色板索引）
static const uint8_t dark_colors_8bpp[COLOR_COUNT] = {
    [COLOR_BG]          = COL_WALL_F,     // 26 最深壁纸色
    [COLOR_BG_PANEL]    = COL_WALL_E,     // 25
    [COLOR_BG_TITLE]    = COL_UI_TITLE_SOFT, // 164
    [COLOR_BG_INPUT]    = COL_FIELD,      // 20
    [COLOR_FG]          = COL_WHITE,      // 15
    [COLOR_FG_SECONDARY]= COL_LGRAY,      // 7
    [COLOR_FG_DISABLED] = COL_DGRAY,      // 8
    [COLOR_ACCENT]      = COL_ACCENT,     // 27
    [COLOR_ACCENT_SOFT] = COL_ACCENT_SOFT,// 28
    [COLOR_ACCENT_HOVER]= COL_PANEL_HI,   // 17
    [COLOR_BORDER]      = COL_SHADOW,     // 31
    [COLOR_BORDER_FOCUS]= COL_ACCENT,     // 27
    [COLOR_SHADOW]      = COL_SHADOW,     // 31
    [COLOR_TASKBAR_BG]  = COL_UI_BG_SOFT, // 163
    [COLOR_TASKBAR_HOVER]= COL_UI_DOCK_HI_SOFT, // 165
    [COLOR_TASKBAR_ACTIVE]= COL_ACCENT,   // 27
    [COLOR_MENU_BG]     = COL_UI_BG_SOFT, // 163
    [COLOR_MENU_HOVER]  = COL_UI_DOCK_HI_SOFT, // 165
    [COLOR_DANGER]      = COL_LRED,       // 1
    [COLOR_WARNING]     = COL_ORANGE,     // 5
    [COLOR_SUCCESS]     = COL_LGREEN,     // 2
};
```

## 2.7 分阶段实现优先级

### Phase 1：分析现有 GUI（无代码变更）

| 项 | 内容 |
|---|------|
| 输入 | 现有 wm.c/gui.c/theme.h/icon.c/gfx.c 代码 |
| 输出 | 现有功能清单、app_t 契约文档、拆分映射表 |
| 依赖 | 无 |
| 验证 | 文档审查 |

### Phase 2：统一 Theme API

| 项 | 内容 |
|---|------|
| 输入 | theme.h 编译期宏、vga.h 调色板、gfx.h 缩放接口 |
| 输出 | theme.c/theme_api.h（运行时令牌表）、theme.h 兼容层（宏委托） |
| 依赖 | Phase 1 |
| 变更范围 | 新增 theme.c/theme_api.h，修改 theme.h（宏委托） |
| 验证 | 编译通过、41 单测全绿、QEMU 启动桌面视觉与升级前一致（兼容层生效） |
| 风险 | 宏从常量变为函数调用，需排查所有使用点 |

### Phase 3：Window Manager + Compositor

| 项 | 内容 |
|---|------|
| 输入 | wm.c 窗口管理逻辑（521-630, 1060-1317）、gfx.h 双缓冲 |
| 输出 | window.c/window.h、compositor.c/compositor.h、safe_callback.c、event_queue.c |
| 依赖 | Phase 2（Theme API） |
| 变更范围 | 从 wm.c 拆分窗口管理/合成/事件队列，wm.c 主循环委托 |
| 验证 | 编译通过、41 单测全绿、QEMU 窗口创建/销毁/拖动/缩放/最大化/最小化正常 |
| 关键 | app_t 契约不变、脏区域合成生效、回调异常隔离 |

### Phase 4：Desktop Shell

| 项 | 内容 |
|---|------|
| 输入 | wm.c 桌面逻辑（832-871, 930-982, 983-1035） |
| 输出 | desktop.c/desktop.h（壁纸/图标/右键菜单） |
| 依赖 | Phase 3（Window Manager + Compositor） |
| 变更范围 | 从 wm.c 拆分桌面外壳 |
| 验证 | 编译通过、41 单测全绿、QEMU 桌面图标/右键菜单/壁纸正常 |

### Phase 5：Taskbar

| 项 | 内容 |
|---|------|
| 输入 | wm.c 任务栏逻辑（872-925, 482-520） |
| 输出 | taskbar.c/taskbar.h（居中布局/运行中应用/时钟/半透明） |
| 依赖 | Phase 3（Window Manager）、Phase 4（Desktop） |
| 变更范围 | 从 wm.c 拆分任务栏，重构为居中布局 |
| 验证 | 编译通过、41 单测全绿、QEMU 任务栏居中/时钟/应用切换正常 |

### Phase 6：Start Menu

| 项 | 内容 |
|---|------|
| 输入 | wm.c 开始菜单逻辑（156-171, 780-831） |
| 输出 | startmenu.c/startmenu.h（分区/搜索/键盘导航） |
| 依赖 | Phase 5（Taskbar）、Phase 7（Animation，可延后） |
| 变更范围 | 从 wm.c 拆分开始菜单，重构为分区布局 |
| 验证 | 编译通过、41 单测全绿、QEMU 开始菜单展开/收起/搜索/启动正常 |

### Phase 7：Animation System

| 项 | 内容 |
|---|------|
| 输入 | 无（新增） |
| 输出 | animation.c/animation.h（动画实例/插值/开关） |
| 依赖 | Phase 3（Compositor） |
| 变更范围 | 新增动画系统，开始菜单展开/收起接入动画 |
| 验证 | 编译通过、41 单测全绿、QEMU 动画流畅不阻塞、可关闭 |

### Phase 8：Control System

| 项 | 内容 |
|---|------|
| 输入 | gui.c 旧控件（168 行） |
| 输出 | control.c/control.h（14 控件/5 态）、focus_manager.c、gui.c 兼容委托 |
| 依赖 | Phase 2（Theme API）、Phase 3（Compositor） |
| 变更范围 | 新增控件系统，gui.c 旧控件委托至新控件 |
| 验证 | 编译通过、41 单测全绿、QEMU 控件 5 态/键盘可达正常 |

### Phase 9：File Manager 改造

| 项 | 内容 |
|---|------|
| 输入 | filemgr.c（现有文件管理器） |
| 输出 | filemgr.c 改造（使用 Control System 控件 + Theme API） |
| 依赖 | Phase 8（Control System） |
| 变更范围 | 修改 filemgr.c，替换旧视觉为新控件 |
| 验证 | 编译通过、41 单测全绿、QEMU 文件管理器视觉统一、功能不变 |

### Phase 10：Editor / Terminal / DevStudio 改造

| 项 | 内容 |
|---|------|
| 输入 | editor.c/terminal.c/devstudio.c/taskmgr.c |
| 输出 | 各应用改造（使用 Control System + Theme API） |
| 依赖 | Phase 8（Control System）、Phase 9（验证模式） |
| 变更范围 | 修改各应用，替换旧视觉为新控件 |
| 验证 | 编译通过、41 单测全绿、QEMU 各应用视觉统一、功能不变 |

## 2.8 风险与缓解策略

| 风险 | 影响 | 概率 | 缓解策略 |
|------|------|------|---------|
| app_t 契约破坏导致既有应用崩溃 | 高 | 低 | 兼容层保留 app_t 签名不变；每 Phase 回归测试 41 单测 + QEMU 验证 |
| theme.h 宏→函数调用导致编译错误 | 中 | 中 | 排查所有使用点，需要常量表达式的场景保留编译期常量（THEME_SCALE/THEME_SF） |
| Dirty Region 合成遗漏区域导致画面残留 | 高 | 中 | 保守策略：首帧/全屏变化/刷新桌面强制全屏标记脏；合并阈值可调 |
| 动画系统阻塞主循环 | 高 | 低 | 动画推进在主循环内非阻塞调用，每帧仅推进进度并标记脏，不等待动画完成 |
| setjmp/longjmp 在裸机环境不可用 | 中 | 低 | 降级为返回值检查方案；safe_callback 提供两种实现可选 |
| wm.c 拆分后全局状态丢失同步 | 高 | 中 | 全局状态迁移至各模块内部静态变量，通过模块接口访问；wm.c 保留兼容入口 |
| 8bpp 路径深色主题色板不足 | 中 | 中 | 复用 COL_UI_* 扩展色（160-165）+ 壁纸扩展色（32-159）；必要时新增调色板项 |
| 半透明/亚克力在 8bpp 不可用 | 低 | 高 | 降级为纯色（spec 5.2.1.10 允许）；LFB 路径使用 gfx_alpha_over_rgb |
| 内存占用超限（8bpp > 2MB / LFB > 8MB） | 中 | 低 | 脏区域列表/动画实例/事件队列容量固定上限；控件池按需创建销毁 |
| 分阶段中间状态视觉不统一 | 低 | 高 | 兼容层保证旧应用在新模块下视觉逐步统一但不阻断；每 Phase 独立验证 |

## 2.9 与现有代码的集成点

| 集成点 | 现有代码 | 新代码 | 集成方式 |
|--------|---------|--------|---------|
| theme.h 宏 | 编译期 #define | theme.c 运行时表 | 宏委托至 theme_get_* 查询 |
| wm.c 主循环 | wm_demo_run | event_queue_dispatch + compositor_compose | wm_demo_run 内部委托 |
| wm.c 窗口管理 | g_app/g_focus/g_drag + draw_window/win_hit | window.c WindowManager | 全局状态迁移，函数委托 |
| wm.c 任务栏 | draw_taskbar | taskbar.c | 函数委托 |
| wm.c 开始菜单 | draw_start_menu + g_start | startmenu.c | 函数委托 |
| wm.c 桌面 | draw_wallpaper/draw_icons | desktop.c | 函数委托 |
| gui.c 控件 | gui_button/gui_textbox/gui_dialog | control.c | 旧函数委托至新控件创建 |
| gfx.c 双缓冲 | gfx_flip 整屏 | compositor_flip | compositor 内部调用 gfx_flip |
| app_t 回调 | draw/on_key/on_mouse/on_tick/on_rmouse | safe_callback 包装 | 回调经 safe_callback 隔离异常 |
| vga.h 调色板 | COL_*(0-31) + COL_UI_*(160-165) | theme.c 深色令牌表 | Theme API 查询返回调色板索引 |
| icon.c 图标 | icon_render/draw_icon | 保留不变 | 直接复用 |
| cjk.c 文本 | cjk_text/cjk_text_w | 保留不变 | 直接复用 |
| aurora_wallpaper.h | 壁纸位图 | desktop.c | draw_wallpaper 迁移至 desktop.c |

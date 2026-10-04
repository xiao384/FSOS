# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 壁纸绘制（极光壁纸缩放 cover + 上下遮罩缓存） | `desktop_draw_wallpaper` 已实现 LFB 缩放缓存与 8bpp 渐变降级 | shell.c:37-54 | 100% |
| 主题令牌系统（颜色/圆角/间距/阴影/动画/模糊查询） | `theme_get_color_idx` / `theme_get_radius` / `theme_get_padding` / `theme_get_metric` 等 API 完备 | theme_api.h:113-156, theme.c:122-242 | 100% |
| 深色主题色板（深蓝背景 + 蓝色强调 #4a9eff + 高对比浅文） | `dark_colors_lfb[]` / `dark_colors_8bpp[]` 已定义 21 项令牌 | theme.c:14-62 | 100% |
| 半透明圆角绘制原语（alpha 叠加） | `gfx_fill_round_rgb_alpha` 已支持圆角+alpha 叠加 | gfx.h:84 | 100% |
| 抗锯齿圆角矩形填充/描边 | `gfx_fill_round_rgb_aa` / `gfx_round_rect_rgb_aa` | gfx.h:68-69 | 100% |
| 窗口圆角/阴影/聚焦边框（现代 chrome 已具备） | `wm_draw_window` 已绘制圆角、阴影、聚焦/非聚焦边框 | window.c:57-84 | 75% |
| 桌面图标选中圆角高亮边框 | `desktop_draw_icons` 已用 `fill_round`+`rect_round` 绘制选中态 | shell.c:67-81 | 75% |
| 任务栏运行指示圆点（应用打开时图标下圆点） | `taskbar_draw` 已在图标底部绘制运行指示圆点 | taskbar.c:48 | 75% |
| 任务栏悬停高亮动画 | `taskbar_draw` 已有 `hover_anim` 与 `ANIM_HOVER` 动画 | taskbar.c:31,44 | 50% |
| RTC 时钟读取与 HH:MM 格式化 | `rtc_update` + 时钟字符串拼接，含 `rtc_ok` 失败占位 | taskbar.c:50-53, taskbar.h:26 | 100% |
| 命中测试框架（HT_CLOSE/HT_MAX/HT_MIN/HT_TITLE/HT_CLIENT） | `wm_hit_test` 已实现标题栏控件命中与客户区命中 | window.c:94-110 | 75% |
| 双显示模式分支（LFB 32bpp / 8bpp 调色板） | 全局 `gfx_is_lfb()` 分支，8bpp 降级路径遍布 shell/taskbar/window | shell.c:39-53, taskbar.c:35-36, window.c:24-25 | 100% |
| 窗口动画状态机（最小化/最大化/打开插值） | `wm_window_anim_begin` / `wm_window_anim_get_geom` / `wm_window_anim_tick` | window.c:111-153 | 100% |
| 合成器局部重绘（脏区裁剪） | `compositor_invalidate` + `wm_draw_all` 区域裁剪 | wm.c:685-723 | 100% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| Dock 居中悬浮（底部居中、左右留壁纸边距、不全宽贴边） | `taskbar_draw` 全宽底部任务栏，`geometry()` 计算 `x=(VGA_W-n*tile)/2` 但被 `tray` 占用右侧 | 输出差异：存量任务栏横跨全宽并右侧独占托盘区；需求要求 Dock 居中悬浮、左右可见壁纸。业务逻辑差异：需移除 `tray` 占位与全宽背景填充，背景仅覆盖 Dock 矩形区域。 | 改造 `taskbar.c` 的 `geometry()` 与 `taskbar_draw` 背景 fill 范围；`taskbar_get_rect` 返回 Dock 实际矩形而非全宽。 |
| Dock 放大效果（鼠标悬停图标放大 ≥1.3 倍） | `taskbar_draw` 悬停仅绘制底部 accent 短条高亮，未放大图标尺寸 | 输入输出差异：存量悬停输出为高亮条；需求输出为图标尺寸放大。业务逻辑差异：需引入放大倍数与单图标尺寸插值。 | 在 `taskbar_draw` 中按悬停态计算放大尺寸，复用 `draw_icon_big(size)` 已有的尺寸参数；新增 `dock_magnify_factor` 令牌。 |
| Dock 移除开始按钮独占/系统托盘/时钟 | `taskbar_draw` 含 `ACT_START`/`ACT_SEARCH` 固定入口与 `tray` 区时钟、"N- V-"托盘 | 业务逻辑差异：需求禁止 Dock 显示开始按钮独占左侧、托盘与时钟。 | 从 `items()` 列表移除 `ACT_START`/`ACT_SEARCH` 或将其改为普通图标；删除 `tray` 区与时钟绘制（时钟迁移至顶部菜单栏）。 |
| 桌面图标右侧起排网格（非左上角 (8,8) 垂直堆叠） | `desktop_icon_rect` 计算 `*x=8+(i/rows)*cellw;*y=8+(i%rows)*cellh`，左上角起始 | 输出差异：存量起始 X=8 左侧；需求起始 X=屏幕宽度−列宽−右边距 右侧。业务逻辑差异：列方向反转，起始 Y 需避开顶部菜单栏高度。 | 改造 `desktop_icon_rect` 起始坐标公式，引入 `desktop_icon_start_x/y` 令牌；`rows` 计算下边界改为 `WM_TASKBAR_Y - topbar_h - margin`。 |
| 窗口控件移至左上角红黄绿圆形 | `wm_draw_window` 控件在右侧 `wm_win_btn_x=a->x+a->w-1-(btn+1)*bs`，绘制叉号/方框/横线 | 输出差异：存量控件位于标题栏右侧、为非圆形符号；需求位于左上角、为红黄绿圆形。业务逻辑差异：控件 X 坐标公式反转，绘制由符号改为填充圆+悬停符号。 | 改造 `wm_win_btn_x` 为左侧公式；`wm_draw_window` 控件绘制段改为圆形填充（复用 `COLOR_DANGER`/`COLOR_WARNING`/`COLOR_SUCCESS`）+悬停符号。 |
| 窗口标题文字移至控件右侧 | `wm_draw_window` 标题在 `x+30`（控件左侧），控件在右侧 | 输出差异：标题与控件左右关系反转。 | 调整标题文字 X 坐标为控件区右边界 + 间距。 |
| 顶部菜单栏恢复（当前 `desktop_topbar_h` 返回 0） | `desktop_topbar_h` 返回 0，`desktop_draw_topbar` 空实现 | 输出差异：存量无顶栏；需求要求顶栏贴顶全宽、左侧菜单名+右侧时钟/状态。 | 实现 `desktop_topbar_h` 返回 `topbar_height` 令牌；实现 `desktop_draw_topbar` 绘制半透明背景+左侧"FSOS"+活动应用名+右侧时钟/状态。 |
| 窗口最大化下边界避开顶部菜单栏 | `wm_toggle_maximize` 最大化几何为 `a->h=WM_TASKBAR_Y`，`WM_TASKBAR_Y=SCREEN_H-WM_TASKBAR_H`，未扣除顶栏 | 边界条件差异：存量最大化窗口顶边贴屏顶；需求要求顶边起始=顶部菜单栏高度。 | 最大化几何 `a->y=desktop_topbar_h()`、`a->h=WM_TASKBAR_Y-desktop_topbar_h()`；`wm_constrain` 上界同步调整。 |
| 标题栏亚克力半透明（当前标题栏为实色 `COLOR_BG_TITLE`） | `wm_draw_window` 标题栏用 `fill_round(x,y,...,title)` 实色填充 | 输出差异：存量实色；需求半透明可透出底层。 | 标题栏填充改为 `gfx_fill_round_rgb_alpha` 半透明路径（LFB），8bpp 保留实色降级。 |

### 1.1.3 需要新增的功能或接口

按业务模块分组：

**A. Dock 模块（taskbar.c 改造）**
- **Dock 放大效果计算**：输入（鼠标坐标、图标列表、基础尺寸），输出（各图标当前帧尺寸）。核心逻辑：悬停图标按 `dock_magnify_factor` 放大，相邻图标可连带渐变放大（至少实现单图标放大）。
- **Dock 底部柔和阴影**：输入（Dock 矩形），输出（Dock 下方阴影带）。核心逻辑：在 Dock 矩形下方绘制 `SHADOW_OFF` 偏移的半透明深色带。
- **Dock 度量令牌**：`dock_height`/`dock_margin_bottom`/`dock_icon_spacing`/`dock_icon_size`/`dock_magnify_factor`，通过 `theme_get_metric` 或新增 `metric_token_t` 枚举项获取。

**B. 顶部菜单栏模块（shell.c 扩展）**
- **顶部菜单栏绘制**：输入（活动应用索引、RTC 时间），输出（顶栏画面：左侧"FSOS"+应用菜单名、右侧时钟+状态指示）。核心逻辑：半透明背景 + 左侧文字 + 右侧文字，低分辨率时省略应用菜单名。
- **顶部菜单栏度量令牌**：`topbar_height`/`topbar_padding_x`/`topbar_item_spacing`。
- **顶栏菜单下拉（占位）**：输入（菜单名坐标），输出（下拉菜单面板）。核心逻辑：点击菜单名展开占位下拉项。依赖：`startmenu` 现有面板绘制可复用风格。

**C. 窗口控件模块（window.c 改造）**
- **窗口控件圆形绘制**：输入（控件中心坐标、颜色、悬停态、符号类型），输出（红/黄/绿圆形按钮，悬停时叠加 ×/−/+ 符号）。核心逻辑：填充圆 + 悬停符号叠加。
- **窗口控件悬停符号**：输入（鼠标坐标、控件矩形），输出（是否显示符号）。核心逻辑：鼠标在控件圆形内时显示对应符号。
- **窗口控件度量令牌**：`win_control_radius`/`win_control_spacing`/`win_control_margin_left`。

**D. 主题令牌扩展（theme.c / theme_api.h）**
- 新增 `metric_token_t` 枚举项：`METRIC_DOCK_HEIGHT`/`METRIC_DOCK_MARGIN_BOTTOM`/`METRIC_DOCK_ICON_SPACING`/`METRIC_DOCK_ICON_SIZE`/`METRIC_DOCK_MAGNIFY_FACTOR`/`METRIC_TOPBAR_HEIGHT`/`METRIC_TOPBAR_PADDING_X`/`METRIC_TOPBAR_ITEM_SPACING`/`METRIC_WIN_CONTROL_RADIUS`/`METRIC_WIN_CONTROL_SPACING`/`METRIC_WIN_CONTROL_MARGIN_LEFT`。
- `theme_get_metric` 实现扩展对应返回值（含 scale 缩放）。

## 1.2 存量功能详细分析

### 1.2.1 Theme API（theme.c / theme_api.h）

**接口契约**
- `theme_get_color_idx(color_token_t)` → `uint8_t`：LFB 模式返回 `COL_UI_BASE+id` 扩展色板索引；8bpp 返回 `dark_colors_8bpp[id]` 既有 VGA 调色板索引。无异常，越界返回 0。
- `theme_get_radius(radius_token_t)` → `int`：返回基础值 × `g_sf`。基础值：窗口/面板/菜单 12px，控件 6px。
- `theme_get_padding(padding_token_t)` → `int`：返回基础值 × `g_sf`。基础值：UNIT 2、SM 6、MD 14、LG 18、CTRL 6、PANEL 16。
- `theme_get_metric(metric_token_t)` → `int`：按 `gfx_height()>=900` 分高低分辨率档返回标题栏/任务栏/行高/图标尺寸等度量。
- `theme_get_blur_radius()` → `int`：当前恒返回 0（毛玻璃降级为半透明纯色）。

**业务规则**
- 主题默认深色（`THEME_MODE_DARK`），`theme_init` 后 `g_sf` 在 LFB 模式恒为 1（原生放大由 `gfx_scale` 负责），8bpp 在 scale≥3 时为 2。
- 颜色令牌 21 项已覆盖背景/前景/强调/边框/阴影/状态色，包含 `COLOR_DANGER`(红 #F44336)/`COLOR_WARNING`(橙 #FF9800)/`COLOR_SUCCESS`(绿 #4CAF50)，可直接复用为窗口控件红黄绿色。

**扩展点**
- `metric_token_t` 枚举可追加新令牌 ID，`theme_get_metric` switch 扩展对应分支即可，不影响既有调用。
- `color_token_t` 已闭合，本需求不新增颜色令牌（红黄绿复用 `COLOR_DANGER`/`COLOR_WARNING`/`COLOR_SUCCESS`）。

**约束**
- `theme_get_metric` 返回值未乘 `g_sf`（与 `theme_get_radius`/`theme_get_padding` 不同），新增 Dock/顶栏/控件度量令牌时需保持一致：要么沿用 `theme_get_metric` 的"按分辨率分档"策略，要么改用 `theme_get_padding` 的"基础值×g_sf"策略。本设计选择沿用 `theme_get_metric` 分档策略，与既有 `METRIC_TASKBAR_HEIGHT`/`METRIC_TITLE_HEIGHT` 保持一致。

### 1.2.2 任务栏（taskbar.c）

**接口契约**
- `taskbar_draw(int mx, int my)` → void：绘制全宽底部任务栏，含开始按钮、搜索、固定应用、运行应用、时钟、托盘。副作用：调用 `rtc_update()`。
- `taskbar_hit_action(int mx, int my)` → int：返回命中的动作 ID（`ACT_*` 或应用索引），未命中返回 -1。
- `taskbar_get_rect(int* x, int* y, int* w, int* h)` → void：填充任务栏矩形，当前返回 `x=0,y=WM_TASKBAR_Y,w=VGA_W,h=WM_TASKBAR_H`（全宽）。

**业务规则**
- `items()` 构建图标列表：`ACT_START`+`ACT_SEARCH`+5 个固定应用（`pinned[]={6,5,8,4,3}`）+运行中非固定应用。
- `geometry()` 计算布局：`tray=VGA_W>=600?140:64`，`tile=WM_TASKBAR_H-8`，按可用宽度居中，但右侧预留 `tray`。
- 运行指示圆点：`g_app[act].open` 时在图标底部 `SCREEN_H-7` 绘制圆点，激活态用 `accent` 色加宽。
- 悬停高亮：`hover_anim`（`ANIM_HOVER` 120ms）驱动底部 accent 短条宽度渐变。

**扩展点**
- `taskbar_draw` 内部 `items()`/`geometry()` 为 static 函数，可重写其列表构建与布局策略而不改对外接口。
- `draw_icon_big(kind,size)` 已支持任意尺寸，放大效果可直接传入更大 size。

**约束**
- `taskbar_get_rect` 被 `wm.c` 的 workarea 计算与局部重绘热区引用，改造为 Dock 后需返回 Dock 实际矩形（居中悬浮），`wm.c` 中 `TASKBAR_Y`/`WM_TASKBAR_Y` 相关的窗口下边界约束需同步调整（窗口下边界应避开 Dock 顶部，或允许窗口覆盖 Dock 悬浮区——macOS 风格中窗口最大化下边界贴屏底，Dock 悬浮于窗口之上，本设计选择窗口最大化下边界贴屏底、Dock 悬浮叠加）。

### 1.2.3 窗口管理器（window.c）

**接口契约**
- `wm_draw_window(app_t* a, int focused)` → void：绘制单窗口，含阴影、标题栏、边框、控件、标题文字、客户区裁剪回调。
- `wm_hit_test(app_t* a, int mx, int my, int* what)` → int：命中测试，`*what` 填充 `HT_CLOSE`/`HT_MAX`/`HT_MIN`/`HT_TITLE`/`HT_CLIENT`/`HT_RESIZE_*`。
- `wm_win_btn_x(app_t* a, int btn)` → int：控件 X 坐标，`btn=0` close、`1` max、`2` min。当前公式 `a->x+a->w-1-(btn+1)*btn_size()`（右侧）。

**业务规则**
- 控件绘制（window.c:67-73）：`btn=0` 绘制叉号（两条交叉线）、`btn=1` 绘制方框（最大化时叠加小方框）、`btn=2` 绘制横线。颜色统一为 `fg`（前景色），无红黄绿区分。
- 标题文字（window.c:75）：`cjk_ui_text_ellipsis(x+30,...)`，X 起始 30px（控件在右侧，标题在左侧）。
- 命中测试（window.c:103-108）：标题栏区 `my<a->y+WM_TITLE_H` 内遍历 3 个控件 `wm_win_btn_x` 命中，未命中控件则 `HT_TITLE`。
- 最大化几何（window.c:52-56）：`a->x=0;a->y=0;a->w=VGA_W;a->h=WM_TASKBAR_Y`，顶边贴屏顶。

**扩展点**
- `wm_win_btn_x` 为独立函数，改公式即可联动 `wm_hit_test` 与 `wm_draw_window`。
- 控件绘制段在 `wm_draw_window` 内联，可整段替换为圆形绘制逻辑。
- `btn_size()` 返回 `WM_TITLE_H+4`，控件尺寸与标题栏高度耦合，可引入 `win_control_radius` 令牌解耦。

**约束**
- `HT_CLOSE`/`HT_MAX`/`HT_MIN` 命中语义不可变（`wm.c` 主循环按此分发关闭/最大化/最小化动作），控件位置改变后命中测试需同步但语义不变。
- `app_t` 结构体契约不可变（draw/on_key/on_mouse/on_tick/on_rmouse 回调签名固定）。

### 1.2.4 桌面外壳（shell.c）

**接口契约**
- `desktop_topbar_h()` → int：当前恒返回 0（顶栏禁用）。
- `desktop_draw_topbar()` → void：当前空实现。
- `desktop_icon_rect(int i, int* x, int* y, int* w, int* h)` → void：计算第 i 个图标矩形。当前 `*x=8+(i/rows)*cellw;*y=8+(i%rows)*cellh`，左上角 (8,8) 起始，按 `rows=(WM_TASKBAR_Y-16)/cellh` 行数列优先排列。
- `desktop_draw_icons(int mx, int my)` → void：绘制全部图标，含悬停/选中高亮、图标图形、文字标签。

**业务规则**
- 图标布局（shell.c:62-66）：`cellw=96`，`cellh=SCREEN_H<300?72:90`，`rows` 按任务栏上方可用高度计算，列优先（先填满第一列再下一列）。
- 选中高亮（shell.c:72-73）：`fill_round`+`rect_round` 圆角高亮，半径硬编码 6（应改用 `RADIUS_CTRL`）。
- `desktop_topbar_h` 被 `wm.c` 的 `wm_draw_all`、`wm_inval_motion`、`wm_layout_init` 引用决定顶栏是否绘制与窗口上边界。

**扩展点**
- `desktop_topbar_h` 返回非零值即可激活顶栏绘制路径（`wm_draw_all` 已有 `if(top_h) desktop_draw_topbar()` 分支）。
- `desktop_icon_rect` 公式可整段替换为右侧起排算法，`desktop_draw_icons`/`desktop_icon_hit` 调用方不变。

**约束**
- `desktop_topbar_h` 返回值变更会联动 `wm_layout_init`（窗口初始 y 应避开顶栏）、`wm_inval_motion`（顶栏热区失效）、`wm_toggle_maximize`（最大化上边界）。这些联动需同步修改。
- `g_icons[]`/`g_nicon` 数据定义在 `wm.c`，图标集合不变。
# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam shadowing false

rectangle "桌面用户" as User

rectangle "FSOS 桌面 GUI 子系统\n(macOS 风格)" as GUI {
    rectangle "shell.c\n顶部菜单栏 + 桌面图标布局" as Shell
    rectangle "taskbar.c → Dock\n居中悬浮 + 放大效果" as Dock
    rectangle "window.c\n窗口控件(红黄绿) + 标题栏亚克力" as Win
    rectangle "theme.c\n令牌扩展(Dock/顶栏/控件度量)" as Theme
    rectangle "wm.c\n主循环 + 合成 + 布局联动" as Wm
}

rectangle "内核图形驱动\n(gfx/vga)" as Drv
rectangle "应用集合\n(app_t 回调不变)" as Apps
rectangle "VMware / QEMU\n显示环境" as VM

User --> GUI : 鼠标/键盘
GUI --> User : 渲染桌面画面

Shell --> Drv : gfx_fill_round_rgb_alpha\n(顶栏半透明)
Dock --> Drv : gfx_fill_round_rgb_alpha\n(Dock 半透明+阴影)
Win  --> Drv : gfx_fill_round_rgb_aa\n(控件圆形) + alpha\n(标题栏亚克力)
Theme --> Shell : theme_get_metric\n(METRIC_TOPBAR_*)
Theme --> Dock  : theme_get_metric\n(METRIC_DOCK_*)
Theme --> Win   : theme_get_metric\n(METRIC_WIN_CONTROL_*)

Wm --> Shell : desktop_topbar_h()\ndesktop_draw_topbar()
Wm --> Dock  : taskbar_draw()\ntaskbar_get_rect()
Wm --> Win   : wm_draw_window()\nwm_hit_test()
Wm --> Theme : theme_get_metric\n(布局度量)

GUI <--> Apps : 窗口状态/启动/聚焦\n(app_t 契约不变)
GUI --> VM : 帧缓冲输出
@enduml
```

**交互说明**
- 上游调用方：桌面用户（鼠标/键盘）→ `wm.c` 主循环 → 分发至 Shell/Dock/Win 绘制。
- 下游依赖：Shell/Dock/Win 均依赖 `gfx/vga` 渲染原语（不修改）与 `theme.c` 令牌查询。
- 模块间通信：`wm.c` 通过 `desktop_topbar_h()`/`taskbar_get_rect()` 获取布局度量联动窗口几何；均为同步函数调用，无跨进程通信。
- 调用频率：`taskbar_draw`/`desktop_draw_topbar`/`wm_draw_window` 每帧调用（局部重绘时按脏区裁剪跳过）。

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam shadowing false

package "GUI 子系统 (first/user/)" {
    component "shell.c" as Shell {
        component "desktop_draw_topbar()\n[新增实现]" as Topbar
        component "desktop_topbar_h()\n[返回 topbar_height 令牌]" as TopbarH
        component "desktop_icon_rect()\n[改造: 右侧起排网格]" as IconRect
        component "desktop_draw_icons()\n[复用, 圆角令牌化]" as IconDraw
    }
    component "taskbar.c → Dock" as Dock {
        component "taskbar_draw()\n[改造: 居中悬浮+放大+阴影]" as DockDraw
        component "taskbar_hit_action()\n[改造: Dock 矩形命中]" as DockHit
        component "taskbar_get_rect()\n[改造: 返回 Dock 实际矩形]" as DockRect
        component "dock_magnify()\n[新增: 放大效果计算]" as DockMag
    }
    component "window.c" as Win {
        component "wm_draw_window()\n[改造: 左上角红黄绿+标题亚克力]" as WinDraw
        component "wm_win_btn_x()\n[改造: 左侧公式]" as WinBtnX
        component "wm_hit_test()\n[同步: 控件命中区左移]" as WinHit
        component "wm_toggle_maximize()\n[改造: 避开顶栏]" as WinMax
    }
    component "theme.c" as Theme {
        component "theme_get_metric()\n[扩展: 新增 11 项令牌]" as ThemeMetric
    }
    component "wm.c" as Wm {
        component "wm_draw_all()\n[联动: 顶栏绘制已存在]" as WmDrawAll
        component "wm_layout_init()\n[改造: 窗口 y 避开顶栏]" as WmLayout
        component "wm_inval_motion()\n[同步: 顶栏/Dock 热区]" as WmInval
    }
}

ThemeMetric --> TopbarH : METRIC_TOPBAR_HEIGHT
ThemeMetric --> DockDraw : METRIC_DOCK_*
ThemeMetric --> WinDraw : METRIC_WIN_CONTROL_*
TopbarH --> WmLayout : 窗口 y 上界
TopbarH --> WinMax : 最大化 y 上界
DockRect --> WmInval : Dock 热区
WinBtnX --> WinHit : 控件命中坐标
@enduml
```

**模块职责**
- **shell.c**：顶部菜单栏绘制（新增实现）、桌面图标布局算法（改造为右侧起排）。壁纸/右键菜单/电源/帮助不变。
- **taskbar.c**：改造为 Dock——居中悬浮布局、放大效果、底部阴影、移除开始按钮独占/托盘/时钟。
- **window.c**：窗口控件移至左上角红黄绿圆形、标题文字移至控件右侧、标题栏亚克力半透明、最大化几何避开顶栏。
- **theme.c**：扩展 `metric_token_t` 枚举与 `theme_get_metric` 实现，新增 Dock/顶栏/控件度量令牌。
- **wm.c**：布局联动——`wm_layout_init` 窗口初始 y 避开顶栏、`wm_inval_motion` 顶栏与 Dock 热区同步、最大化几何上界避开顶栏。

**配置项及取值策略**
- 所有度量通过 `theme_get_metric` 获取，按 `gfx_height()>=900` 分高低分辨率档（与既有 `METRIC_TITLE_HEIGHT`/`METRIC_TASKBAR_HEIGHT` 策略一致）。
- 半透明 alpha 值：Dock/顶栏/标题栏 LFB 模式取 180~240（spec 6.5.1），本设计统一取 220（兼顾半透明感与可读性），8bpp 模式降级为实色。

### 2.1.3 实现设计文档

#### Dock 放大效果状态机

```plantuml
@startuml
title Dock 图标放大效果状态机

state "正常尺寸" as Normal
state "放大中" as Magnifying
state "放大态" as Magnified
state "收缩中" as Shrinking

[*] --> Normal

Normal --> Magnifying : 鼠标进入图标区\n(触发 anim_create ANIM_HOVER)
Magnifying --> Magnified : 动画完成\n(size = base × magnify_factor)
Magnified --> Shrinking : 鼠标离开图标区\n(触发 anim_create ANIM_HOVER)
Shrinking --> Normal : 动画完成\n(size = base)

Magnifying --> Shrinking : 鼠标快速离开\n(anim_cancel + 重启)
Shrinking --> Magnifying : 鼠标快速进入\n(anim_cancel + 重启)
@enduml
```

**触发条件与处理策略**
- 进入图标区：复用既有 `hover_anim`（`ANIM_HOVER` 120ms），动画进度驱动尺寸从 `base` 插值至 `base × magnify_factor`。
- 离开图标区：`anim_cancel` 后重启 `ANIM_HOVER`，进度驱动尺寸从当前值插值回 `base`。
- 快速切换：`anim_cancel` 取消当前动画后重启，避免尺寸跳变。
- 相邻图标连带放大（可选增强）：按距离悬停图标的索引差衰减放大倍数，本设计优先实现单图标放大（spec 5.1.1.5 要求 ≥1.3 倍，相邻连带为加分项）。

#### 窗口控件悬停符号流程

```plantuml
@startuml
title 窗口控件悬停符号显示流程

start
:绘制窗口标题栏;
:计算三控件中心坐标\n(左上角, 间距 win_control_spacing);
if (LFB 32bpp?) then (是)
    :gfx_fill_round_rgb_aa\n绘制红/黄/绿圆形;
else (否, 8bpp)
    :gfx_fill_round_idx\nCOL_LRED/COL_YELLOW/COL_LGREEN;
endif
if (鼠标在控件圆形内?) then (是)
    :叠加符号\n(红:×  黄:−  绿:+);
else (否)
    :保持纯色圆点;
endif
:绘制标题文字于控件右侧;
stop
@enduml
```

#### 顶部菜单栏绘制活动图

```plantuml
@startuml
title 顶部菜单栏绘制流程

start
:获取 topbar_height = theme_get_metric(METRIC_TOPBAR_HEIGHT);
if (LFB 32bpp?) then (是)
    :gfx_fill_round_rgb_alpha\n(0,0,VGA_W-1,topbar_h-1, r=0, alpha=220);
else (否)
    :gfx_fill_idx 实色\n(COLOR_BG_TASKBAR 索引);
endif
if (VGA_W >= 480?) then (是)
    :左侧绘制 "FSOS" + 活动应用菜单名;
else (否, 低分辨率)
    :左侧仅绘制 "FSOS";
endif
:右侧绘制时钟 HH:MM;
if (rtc_ok?) then (是)
    :格式化 rtc_h:rtc_m;
else (否)
    :显示 "--:--";
endif
:右侧绘制状态指示占位\n(网络/音量, 从右向左);
stop
@enduml
```

## 2.2 接口设计

### 2.2.1 总体设计

本需求不新增对外公开接口，全部通过对既有接口的**实现改造**完成，保证 `app_t` 回调契约、`HT_*` 命中语义、`taskbar_*`/`desktop_*`/`wm_*` 函数签名不变。仅 `theme_api.h` 的 `metric_token_t` 枚举扩展新增项（向后兼容的枚举追加）。

| 接口分类 | 接口 | 变更类型 | 稳定性 |
|---------|------|---------|--------|
| 顶栏 | `desktop_topbar_h()` | 实现改造（返回值 0→topbar_height） | 稳定 |
| 顶栏 | `desktop_draw_topbar()` | 实现改造（空→完整绘制） | 稳定 |
| 桌面图标 | `desktop_icon_rect()` | 实现改造（左侧→右侧起排） | 稳定 |
| Dock | `taskbar_draw()` | 实现改造（全宽→居中悬浮+放大） | 稳定 |
| Dock | `taskbar_hit_action()` | 实现改造（全宽→Dock 矩形命中） | 稳定 |
| Dock | `taskbar_get_rect()` | 实现改造（全宽→Dock 实际矩形） | 稳定 |
| 窗口 | `wm_draw_window()` | 实现改造（右侧叉框横→左侧红黄绿圆+亚克力标题） | 稳定 |
| 窗口 | `wm_win_btn_x()` | 实现改造（右侧公式→左侧公式） | 稳定 |
| 窗口 | `wm_hit_test()` | 实现同步（控件命中区随左移） | 稳定 |
| 窗口 | `wm_toggle_maximize()` | 实现改造（y 上界避开顶栏） | 稳定 |
| 窗口 | `wm_constrain()` | 实现改造（y 上界避开顶栏） | 稳定 |
| 主题 | `theme_get_metric()` | 实现扩展（新增 11 项令牌分支） | 稳定 |
| 主题 | `metric_token_t` 枚举 | 枚举追加（向后兼容） | 稳定 |
| 布局 | `wm_layout_init()` (wm.c static) | 实现改造（窗口 y 避开顶栏） | 内部 |
| 布局 | `wm_inval_motion()` (wm.c static) | 实现同步（顶栏+Dock 热区） | 内部 |

**接口变更策略**：零签名变更。所有改造限于函数体内实现替换，调用方（`wm.c` 主循环、`compositor`）无需修改调用代码（`wm_layout_init`/`wm_inval_motion` 为 wm.c 内部 static，随 wm.c 同文件改造）。

### 2.2.2 接口清单

#### 顶栏接口组（shell.c）

**`int desktop_topbar_h(void)`**
- 业务说明：返回顶部菜单栏高度（逻辑像素），供 `wm.c` 布局联动与窗口上边界计算。
- 前置条件：`theme_init` 已调用。
- 后置条件：返回 `theme_get_metric(METRIC_TOPBAR_HEIGHT)`，范围 20~28px。
- 异常映射：无异常（纯计算）。
- 调用示例：`int th = desktop_topbar_h(); /* 窗口 y 上界 = th */`

**`void desktop_draw_topbar(void)`**
- 业务说明：绘制顶部菜单栏——半透明亚克力背景 + 左侧"FSOS"+活动应用菜单名 + 右侧时钟+状态指示。
- 前置条件：`theme_init` 已调用；壁纸已绘制（顶栏叠加于壁纸之上）。
- 后置条件：顶栏区域 `[0,0,VGA_W-1,topbar_h-1]` 已绘制；`rtc_update` 已调用。
- 异常映射：`rtc_ok=0` 时时钟显示"--:--"占位，不抛异常。
- 调用示例：`if (desktop_topbar_h() > 0) desktop_draw_topbar();`

#### Dock 接口组（taskbar.c）

**`void taskbar_draw(int mx, int my)`**
- 业务说明：绘制底部居中悬浮 Dock——半透明圆角背景 + 底部阴影 + 固定/运行应用图标 + 放大效果 + 运行指示圆点。
- 前置条件：`theme_init` 已调用；壁纸已绘制。
- 后置条件：Dock 矩形区域已绘制；`rtc_update` 不在此调用（时钟迁移至顶栏）。
- 异常映射：图标总数超屏宽时自动缩小图标尺寸（下限 16px）；8bpp 降级为实色圆角。
- 调用示例：`taskbar_draw(mx, my);`

**`int taskbar_hit_action(int mx, int my)`**
- 业务说明：返回 Dock 图标命中的动作 ID（`ACT_*` 或应用索引），未命中返回 -1。
- 前置条件：无。
- 后置条件：返回值 ∈ {-1, ACT_*, 0..NAPP-1}。
- 调用示例：`int act = taskbar_hit_action(mx, my); if (act >= 0) wm_launch_app(act);`

**`void taskbar_get_rect(int* x, int* y, int* w, int* h)`**
- 业务说明：填充 Dock 实际矩形（居中悬浮，非全宽）。
- 前置条件：无。
- 后置条件：`*x`/`*y`/`*w`/`*h` 为 Dock 矩形坐标。
- 调用示例：`int dx,dy,dw,dh; taskbar_get_rect(&dx,&dy,&dw,&dh);`

#### 窗口接口组（window.c）

**`void wm_draw_window(app_t* a, int focused)`**
- 业务说明：绘制单窗口——阴影 + 圆角标题栏(亚克力半透明) + 左上角红黄绿圆形控件 + 标题文字(控件右侧) + 聚焦/非聚焦边框 + 客户区裁剪回调。
- 前置条件：`a` 非空；`a->open` 为真。
- 后置条件：窗口区域已绘制；`a->draw` 回调已被裁剪调用。
- 异常映射：`a->draw` 为 NULL 时跳过客户区；8bpp 标题栏降级实色、控件降级 `COL_LRED`/`COL_YELLOW`/`COL_LGREEN`。
- 调用示例：`wm_draw_window(&g_app[i], (wm_get_focus()==i));`

**`int wm_win_btn_x(app_t* a, int btn)`**
- 业务说明：返回控件 X 坐标（左上角排列，`btn=0` close 红、`1` min 黄、`2` max 绿）。
- 前置条件：`a` 非空。
- 后置条件：返回值 = `a->x + win_control_margin_left + btn × (2 × win_control_radius + win_control_spacing)`。
- 调用示例：`int bx = wm_win_btn_x(a, 0); /* 红色控件 X */`

> **注意**：`btn` 序号语义调整为 macOS 顺序（0=close 红、1=min 黄、2=max 绿），`wm_hit_test` 内 `i==0?HT_CLOSE:i==1?HT_MIN:HT_MAX` 映射同步调整（存量 `i==1` 映射 `HT_MAX`，需改为 `HT_MIN`）。

**`int wm_hit_test(app_t* a, int mx, int my, int* what)`**
- 业务说明：命中测试，控件命中区随 `wm_win_btn_x` 左移同步。
- 前置条件：`a` 非空。
- 后置条件：`*what` ∈ {HT_NONE, HT_CLOSE, HT_MAX, HT_MIN, HT_TITLE, HT_CLIENT, HT_RESIZE_*}。
- 调用示例：`int what; if (wm_hit_test(a, mx, my, &what) && what==HT_CLOSE) destroy_app(i);`

#### 主题接口组（theme.c / theme_api.h）

**`int theme_get_metric(metric_token_t id)`**
- 业务说明：返回度量令牌值，新增 11 项 Dock/顶栏/控件度量分支。
- 前置条件：`theme_init` 已调用。
- 后置条件：返回值按 `gfx_height()>=900` 分高低分辨率档。
- 新增令牌返回值（低分辨率档 / 高分辨率档）：
  - `METRIC_DOCK_HEIGHT`：56 / 64
  - `METRIC_DOCK_MARGIN_BOTTOM`：6 / 8
  - `METRIC_DOCK_ICON_SPACING`：12 / 14
  - `METRIC_DOCK_ICON_SIZE`：40 / 48
  - `METRIC_DOCK_MAGNIFY_FACTOR`：150（=1.5×100，定点数）/ 150
  - `METRIC_TOPBAR_HEIGHT`：24 / 28
  - `METRIC_TOPBAR_PADDING_X`：12 / 14
  - `METRIC_TOPBAR_ITEM_SPACING`：20 / 24
  - `METRIC_WIN_CONTROL_RADIUS`：6 / 7
  - `METRIC_WIN_CONTROL_SPACING`：8 / 10
  - `METRIC_WIN_CONTROL_MARGIN_LEFT`：12 / 14
- 调用示例：`int dock_h = theme_get_metric(METRIC_DOCK_HEIGHT);`
## 2.3 数据模型

### 2.3.1 设计目标

**需支持的业务场景**
- Dock 居中悬浮布局与放大交互（5.1）
- 顶部菜单栏全宽半透明绘制与时钟刷新（5.2）
- 桌面图标右侧起排网格（5.3）
- 窗口左上角红黄绿圆形控件与亚克力标题栏（5.4/5.5）

**性能、容量、扩展性目标**
- Dock 图标容量上限 NAPP+2=12（固定区+运行区），超屏宽自动缩小（下限 16px）。
- 顶栏时钟每帧刷新（复用既有 `rtc_update`，无新增开销）。
- 放大效果复用既有 `anim_id_t` 动画池，无新增数据结构。

**与存量数据的兼容策略**
- `app_t` 结构体不变（x/y/w/h/open/minimized/maximized/ox/oy/ow/oh/z + 回调指针）。
- `g_app[NAPP]` 数组不变。
- `g_icons[]`/`g_nicon` 不变。
- `metric_token_t` 枚举仅追加新项，既有枚举值不变（向后兼容）。

### 2.3.2 模型实现

```plantuml
@startuml
title GUI 子系统核心数据模型

class metric_token_t <<enum>> {
  + METRIC_TITLE_HEIGHT
  + METRIC_TASKBAR_HEIGHT
  + METRIC_ROW_HEIGHT
  + METRIC_ICON_SIZE
  + METRIC_BORDER_WIDTH
  + METRIC_MARGIN
  + METRIC_DOCK_HEIGHT
  + METRIC_DOCK_MARGIN_BOTTOM
  + METRIC_DOCK_ICON_SPACING
  + METRIC_DOCK_ICON_SIZE
  + METRIC_DOCK_MAGNIFY_FACTOR
  + METRIC_TOPBAR_HEIGHT
  + METRIC_TOPBAR_PADDING_X
  + METRIC_TOPBAR_ITEM_SPACING
  + METRIC_WIN_CONTROL_RADIUS
  + METRIC_WIN_CONTROL_SPACING
  + METRIC_WIN_CONTROL_MARGIN_LEFT
}

class app_t {
  + name : const char*
  + x : int
  + y : int
  + w : int
  + h : int
  + open : int
  + minimized : int
  + maximized : int
  + ox : int
  + oy : int
  + ow : int
  + oh : int
  + z : int
  + draw : void(*)(int,int,int,int)
  + on_key : int(*)(int)
  + on_mouse : int(*)(int,int,int)
  + on_tick : int(*)(void)
  + on_rmouse : int(*)(int,int)
}

class icon_entry_t {
  + label : const char*
  + act : int
  + kind : int
}

class wm_anim_t {
  + id : anim_id_t
  + fx : int
  + fy : int
  + fw : int
  + fh : int
  + tx : int
  + ty : int
  + tw : int
  + th : int
  + pending : wm_anim_pending_t
}

note "app_t / icon_entry_t / wm_anim_t\n结构不变, 仅 metric_token_t 枚举追加" as N1

metric_token_t .. N1
app_t .. N1
icon_entry_t .. N1
wm_anim_t .. N1

@enduml
```

**对象关系说明**
- `metric_token_t`（枚举）：唯一扩展点，追加 11 项 Dock/顶栏/控件度量令牌。由 `theme_get_metric` 查询，供 shell.c/taskbar.c/window.c/wm.c 布局计算使用。
- `app_t`（结构体，不变）：应用窗口状态，`g_app[NAPP]` 数组定义于 wm.c。本需求不修改其字段，仅修改 `wm_toggle_maximize`/`wm_constrain` 对 `y`/`h` 的约束逻辑（上界避开顶栏）。
- `icon_entry_t`（结构体，不变）：桌面图标条目，`g_icons[]`/`g_nicon` 定义于 wm.c。本需求仅修改 `desktop_icon_rect` 的坐标计算公式，数据不变。
- `wm_anim_t`（结构体，不变）：窗口动画状态，`g_wma[NAPP]` 定义于 window.c。Dock 放大效果复用既有 `anim_id_t`（`hover_anim`），不新增动画结构。

**对象创建与销毁策略**
- 无新增对象生命周期。`metric_token_t` 枚举为编译期常量，无运行时分配。
- Dock 放大效果状态隐式存储于 taskbar.c 既有 static 变量 `hovered`/`hover_anim`，无新增静态状态。

**持久化策略**
- 无持久化需求。所有布局度量为运行时计算（`theme_get_metric` 按 `gfx_height()` 分档），不写入磁盘。
- 主题模式（深色/浅色）持久化策略不变（当前 `g_theme_mode` 为内存态，本需求不改变）。

## 2.4 关键方案决策

### 决策 1：Dock 与窗口最大化下边界的关系

**选项**
- A：窗口最大化下边界贴屏底，Dock 悬浮叠加于窗口之上（macOS 风格）。
- B：窗口最大化下边界避开 Dock 顶部，Dock 始终不被窗口遮挡。

**选择**：A（Dock 悬浮叠加）。

**理由**：spec 5.1.1.1 要求 Dock"悬浮"且"左右可见壁纸边距"，macOS 风格中最大化窗口占满工作区、Dock 悬浮于底部。选项 B 会导致最大化窗口底部留出 Dock 高度的空白带，不符合 macOS 视觉语言。`WM_TASKBAR_Y` 保持为 `SCREEN_H - WM_TASKBAR_H` 不变（窗口最大化下界贴屏底），Dock 通过 `taskbar_get_rect` 返回悬浮矩形，绘制顺序在窗口之后（`wm_draw_all` 中 `draw_taskbar` 在窗口循环之后），自然叠加。

### 决策 2：Dock 是否保留开始按钮与搜索入口

**选项**
- A：完全移除 `ACT_START`/`ACT_SEARCH`，Dock 仅含固定应用+运行应用。
- B：将开始按钮/搜索改为普通 Dock 图标（不独占左侧）。

**选择**：B（保留为普通图标）。

**理由**：spec 5.1.1.7 禁止"开始按钮独占左侧"，但未禁止开始菜单功能本身。FSOS 的开始菜单（`startmenu.c`）是应用启动核心入口，完全移除会破坏现有功能（违反 DFX 4.2.2 不回归约束）。将 `ACT_START`/`ACT_SEARCH` 作为普通图标纳入 Dock 图标列表（不独占左侧、无特殊样式），既满足 macOS 风格又保留功能。`items()` 列表构建移除"开始按钮独占"的特殊布局，统一按普通图标排列。

### 决策 3：顶部菜单栏时钟与 Dock 时钟的去重

**选项**
- A：时钟仅显示在顶部菜单栏，Dock 移除时钟。
- B：两处都显示时钟。

**选择**：A（仅顶栏）。

**理由**：spec 5.1.1.7 明确禁止 Dock 显示时钟，spec 5.2.1.4 要求顶栏右侧显示时钟。`taskbar_draw` 中的 `rtc_update` 调用与时钟绘制迁移至 `desktop_draw_topbar`。`rtc_update` 本身仅刷新 `rtc_h/rtc_m/rtc_s` 全局变量，调用位置迁移不影响数据正确性。

### 决策 4：窗口控件 btn 序号语义重映射

**选项**
- A：保持 `btn=0` close、`1` max、`2` min 的存量序号，仅改变绘制顺序为红黄绿（close 红、max 绿、min 黄）。
- B：重映射 `btn=0` close 红、`1` min 黄、`2` max 绿，对齐 macOS 视觉顺序。

**选择**：B（重映射为 macOS 顺序）。

**理由**：spec 5.4.1.1 要求"自左向右依次为关闭（红）、最小化（黄）、最大化/全屏（绿）"。`wm_win_btn_x` 改为左侧公式后，`btn=0` 在最左（红/close）、`btn=1` 居中（黄/min）、`btn=2` 在右（绿/max）。`wm_hit_test` 内映射同步改为 `i==0?HT_CLOSE:i==1?HT_MIN:HT_MAX`。此变更限于 window.c 内部，`HT_CLOSE`/`HT_MIN`/`HT_MAX` 命中语义不变，wm.c 主循环按 `HT_*` 分发动作的逻辑无需修改。

### 决策 5：标题栏亚克力实现方式

**选项**
- A：启用 `theme_get_blur_radius` 毛玻璃模糊（需稳定背景缓存）。
- B：仅用 `gfx_fill_round_rgb_alpha` 半透明纯色叠加（无模糊）。

**选择**：B（半透明纯色，不启用模糊）。

**理由**：`theme_get_blur_radius` 当前恒返回 0（theme.c:219 注释"Blur needs a stable cached backdrop; keep the cheap translucent path"）。启用真模糊需引入背景缓存与卷积，性能风险高（DFX 4.1.1 帧率不回归约束）。`gfx_fill_round_rgb_alpha` 半透明叠加已能呈现"透过底层壁纸的深色磨砂"视觉（spec 5.5.1.1 验收条件为"半透明可透出底层"，未强制要求模糊）。alpha 取 220 兼顾半透明感与文字可读性。8bpp 模式降级为 `COLOR_BG_TITLE` 实色（spec 5.5.3.1）。

### 决策 6：桌面图标右侧起排的列数计算

**选项**
- A：固定单列靠右，超出时向左扩展列。
- B：按可用宽度计算多列，从右向左填充。

**选择**：A（单列靠右，超出向左扩展）。

**理由**：spec 5.3.1.1 要求"从屏幕右侧边缘向左、自上而下网格排列"，spec 5.3.3.2 异常场景要求"自动增加列数向左扩展"。`desktop_icon_rect` 改为：起始 X = `VGA_W - cellw - right_margin`，第一列自上而下填充（行数 = `(WM_TASKBAR_Y - topbar_h - top_margin) / cellh`），超出第一列后向左扩展（`x = start_x - col * cellw`）。这与存量列优先算法对称（存量从左向右，改为从右向左），改动最小。

### 决策 7：metric_token_t 扩展 vs 新增独立查询函数

**选项**
- A：扩展 `metric_token_t` 枚举，复用 `theme_get_metric` 统一查询。
- B：新增 `theme_get_dock_height`/`theme_get_topbar_height` 等独立函数。

**选择**：A（扩展枚举，复用统一查询）。

**理由**：spec 4.4.1 要求"通过现有 Theme API 获取"，`theme_get_metric` 已是现有 API。独立函数会增殖 API 表面，违反"复用现有 API"约束。`metric_token_t` 枚举追加是向后兼容操作（既有枚举值不变，新值追加在末尾），`theme_get_metric` switch 扩展新分支即可。命名遵循 snake_case（PREFERENCE_1）：枚举项 `METRIC_DOCK_HEIGHT` 等均为大写 snake_case，符合 C 枚举惯例。

## 2.5 改造影响范围与联动清单

| 文件 | 改造内容 | 联动点 |
|------|---------|--------|
| theme_api.h | `metric_token_t` 枚举追加 11 项 | theme.c switch 扩展 |
| theme.c | `theme_get_metric` 新增 11 项分支返回值 | 无（纯追加） |
| shell.c | `desktop_topbar_h` 返回 `METRIC_TOPBAR_HEIGHT`；`desktop_draw_topbar` 实现顶栏绘制；`desktop_icon_rect` 改右侧起排；`desktop_draw_icons` 圆角半径改 `RADIUS_CTRL` | wm.c `wm_draw_all`/`wm_layout_init`/`wm_inval_motion` 联动顶栏高度 |
| taskbar.c | `geometry()` 改居中悬浮（移除 tray 占位）；`taskbar_draw` 背景改 Dock 矩形+阴影+放大；`items()` 移除开始按钮独占；`taskbar_get_rect` 返回 Dock 矩形；移除时钟/托盘绘制 | wm.c `TASKBAR_Y`/`WM_TASKBAR_Y` 引用不变（Dock 悬浮叠加） |
| window.c | `wm_win_btn_x` 改左侧公式；`wm_draw_window` 控件改红黄绿圆形+标题亚克力+标题文字右移；`wm_hit_test` 控件映射改 `HT_MIN`/`HT_MAX`；`wm_toggle_maximize`/`wm_constrain` y 上界避开顶栏 | wm.c 最大化/约束调用不变（语义不变） |
| wm.c | `wm_layout_init` 窗口初始 y 避开 `desktop_topbar_h()`；`wm_inval_motion` 顶栏热区已存在（`top_h` 变量）无需改、Dock 热区改用 `taskbar_get_rect` | 无对外接口变更 |

**不改动文件**：gfx.c/gfx.h（渲染原语）、vga.c/vga.h（调色板）、app.c 及各应用（editor/filemgr/terminal 等，app_t 契约不变）、compositor.c（合成器接口不变）、animation.c（动画系统复用）、icon.c（图标绘制复用）、cjk.c（文字绘制复用）。

## 2.6 验证策略

| DFX 约束 | 验证方法 |
|---------|---------|
| 4.1.1 帧率不回归 | VMware 中运行桌面交互，对比改造前后帧率（目标 ≥30 FPS）；Dock/顶栏半透明叠加用 `gfx_fill_round_rgb_alpha` 单次填充，无逐像素卷积 |
| 4.1.2 Dock 渲染耗时 ≤15% | Dock 含 10 图标单帧绘制，`gfx_fill_round_rgb_alpha` 一次背景 + 10 次 `draw_icon_big`，远低于全屏 15% |
| 4.1.3 顶栏渲染耗时 ≤5% | 顶栏单次 `gfx_fill_round_rgb_alpha` + 少量文字绘制 |
| 4.2.1 构建通过 | CMake 完整构建无新增错误/警告 |
| 4.2.2 功能不回归 | 逐个应用（10 个）执行打开→操作→关闭，行为与改造前一致 |
| 4.2.3 双显示模式 | 32bpp LFB 与 8bpp 调色板分别启动，布局正确 |
| 4.4.1 令牌复用 | 审查新增绘制代码，颜色/半径/间距均经 `theme_get_*` 获取 |
| 4.4.2 snake_case | 审查新增函数命名（`dock_magnify` 等均为 snake_case） |
| 4.5.1 分辨率自适应 | 320x200 / 1024x768 / 1920x1080 三档验证布局无溢出 |
| 4.5.2 窗口几何兼容 | 逐个应用打开，窗口完全可见可操作 |


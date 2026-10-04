# FSOS GUI 视觉对齐与编译器修复技术设计文档

> **特性名称**：gui_visual_align
> **设计依据**：`.codeartsdoer/specs/gui_visual_align/spec.md`（1152 行需求规格，含 5.1~5.10 能力模块、21 项视觉差距清单 G01~G21、登录界面 8 类差距 G22~G29）
> **前序特性**：`gui_framework`（GUI Framework 全面升级，已建立 Theme API / 合成器 / 事件队列 / 动画系统 / 控件系统 / safe_callback 等基础设施）
> **视觉基准**：概念图 `5b97d528-ad7f-468c-83fe-d698c09f44d3 (1).png`
> **关键约束**：
> - 不破坏 app_t 回调契约（draw/on_key/on_mouse/on_tick/on_rmouse）
> - 裸机性能优先：保持 Dirty Region 局部重绘，动画不阻塞系统
> - theme.h 宏已从常量变为函数调用，不能在数组大小/switch-case 等需要常量表达式处使用
> - 裸机 setjmp 不可靠：safe_callback 采用返回值检查方案
> - 不破坏既有 user_verify 鉴权语义与密码掩码安全
> - 用户偏好：C/C++、CLion IDE、深色主题、半透明亚克力、圆角、柔和阴影、蓝色强调、高对比浅色文字、简洁精致

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

本特性为收敛式对齐，前序 `gui_framework` 已建立完整基础设施。以下需求与存量代码高度匹配，仅需参数微调或接入即可满足。

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 运行时 Theme API（颜色/字体/圆角/间距/阴影/动画时长） | `theme_get_color/theme_get_radius/theme_get_padding/theme_get_font_*` 21 颜色令牌 + 4 圆角 + 6 间距 + 5 字体 | `first/user/theme_api.h:37-148`、`first/user/theme.c:12-231` | 100% |
| 深色/浅色主题切换 | `theme_set_mode/theme_get_mode` + 深色/浅色两套令牌表 | `first/user/theme.c:12-110, 223-231` | 100% |
| 8bpp/LFB/GOP 三路径降级 | `theme_get_color_idx` 量化 + `gfx_is_lfb()` 路径判定 | `first/user/theme.c:150-156`、`first/user/theme.h:18-19` | 100% |
| 分辨率自适应缩放 | `THEME_SCALE=gfx_font_scale()` + `theme_get_scale_factor()` + 令牌按 `g_sf` 缩放 | `first/user/theme.h:18-19`、`first/user/theme.c:130-135, 184-198` | 100% |
| Dirty Region 局部重绘 | `compositor_invalidate/compositor_merge/compositor_compose` 32 脏区 + 相邻合并 | `first/user/compositor.c:44-142`、`first/user/wm.c:1257-1299` | 100% |
| 双缓冲合成上屏 | `compositor_flip` → `gfx_flip` 翻页 | `first/user/compositor.c:144-146`、`first/user/wm.c:1298` | 100% |
| 事件队列（环形缓冲 + 驱动采集） | `event_queue_push/pop/poll_from_drivers` 64 容量 + 鼠标边沿 + 键盘 | `first/user/event_queue.c:29-117`、`first/user/event_queue.h:14-56` | 75% |
| 回调异常隔离（返回值检查方案） | `safe_callback_draw/on_key/on_mouse/on_tick/on_rmouse` | `first/user/safe_callback.c:15-46`、`first/user/safe_callback.h:14-28` | 100% |
| 动画系统（非阻塞 + 定点插值 + 全局开关） | `anim_create/tick/get_progress/set_enabled` 16 实例池 + ease-out | `first/user/animation.c:21-97`、`first/user/animation.h:34-58` | 100% |
| 统一控件系统（14 类型 × 5 态 + 焦点管理器） | `control_t` + `control_draw/on_mouse/on_key` + `focus_manager_*` | `first/user/control.c:35-225`、`first/user/control.h:40-81` | 100% |
| 窗口视觉（圆角/标题栏/系统按钮/阴影/聚焦区分） | `wm_draw_window` + 交通灯按钮 + 标题栏渐变 + 聚焦/失焦边框 | `first/user/window.c:63-130` | 75% |
| 顶部状态栏（全宽/FSOS 标识/托盘/时间） | `desktop_draw_topbar` + 玻璃顶栏 + 徽标 + 日期时间 + 电池/音量/wifi | `first/user/shell.c:87-130` | 75% |
| 桌面图标（左侧垂直/选中/双击启动） | `desktop_draw_icons/desktop_icon_hit` + 悬停/选中反馈 + 标签投影 | `first/user/shell.c:135-155` | 75% |
| 底部 Dock（居中悬浮/半透明圆角/运行指示） | `taskbar_draw/taskbar_hit_action` + 玻璃 Dock + 运行指示点 | `first/user/taskbar.c:49-92` | 50% |
| 右侧控制面板（滑出/用户卡/系统信息/快捷操作/收起） | `sidebar_draw/sidebar_on_click` + 几何推导 + 动画 + 磁盘缓存 | `first/user/sidebar.c:305-474` | 75% |
| 控制面板展开/收起动画 | `sidebar_set_open` + `anim_create(ANIM_WINDOW_OPEN/CLOSE)` + `prog()` 插值 | `first/user/sidebar.c:272-291` | 100% |
| 应用回调契约（app_t） | `app_t` 结构 + `draw/on_key/on_mouse/on_tick/on_rmouse` 五回调 | `first/user/window.h:34-47` | 100% |
| 会话重置（注销/切换用户清理残留） | `wm_session_reset` 关闭所有窗口 + 重置焦点/布局/状态 | `first/user/wm.c:892-905` | 100% |
| 编译运行链路（按扩展名分派 + 输出回填） | `lang_launch` + `lang_find` + `console_emit/drain` + `mod_load_run` | `first/user/lang.c:72-91`、`first/user/module.c:28-46, 170-177` | 75% |
| DevStudio 编辑/运行/输出面板 | `devstudio_draw/devstudio_key/devstudio_on_mouse` + 输出面板 | `first/user/devstudio.c:280-552` | 75% |
| 登录界面（用户列表 + 密码框 + 登录按钮） | `screen_login/draw_login_list` + `user_verify` + 掩码 | `first/user/app.c:54-167` | 50% |
| 密码掩码安全 | `pass[]` + `*` 掩码 + `user_verify` 校验 | `first/user/app.c:110-113, 156-163` | 100% |
| 中英文混排文本 + 截断省略 | `cjk_text/cjk_text_w/cjk_ui_text_ellipsis` | `first/user/cjk.h`、`first/user/cjk.c` | 100% |
| AA 圆角/渐变/混色/半透明原语 | `gfx_fill_round_rgb_aa/gfx_gradient_v_rgb/gfx_fill_rgb_alpha` | `first/kernel/drivers/gfx.h` | 100% |

### 1.1.2 需要扩展的功能

以下需求与存量代码部分匹配，需在现有基础上改造。差异已对照 spec 0.3 节 21 项差距清单 G01~G21 与 0.3.1 节登录界面 8 类差距 G22~G29。

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 令牌对齐概念图基准值（G06/G07） | `dark_colors_lfb[]` 面板底色 `0x00112238`、强调色 `0x005BC0FF` | 概念图面板底色 `#1e1e2e`、强调色 `#4a9eff`、进度条槽 `#3a3a4e`；现有色值偏差导致整体色调偏蓝而非概念图的蓝紫灰 | 修改 `theme.c` 深色令牌表 `dark_colors_lfb[]` 中 `COLOR_BG_PANEL/COLOR_ACCENT/COLOR_HOVER/COLOR_FIELD` 等为概念图基准值；8bpp 降级表同步调整至最接近的既有调色板索引 |
| 圆角收敛至 12~16px（G08） | `theme_get_radius` 窗口 8、面板 8、控件 6；`taskbar.c` Dock 圆角硬编码 22；`sidebar.c` card 圆角硬编码 18 | 概念图卡片圆角 12~16px、Dock 圆角 12~16px；现有 Dock 22px、面板卡片 18px 偏大 | 调整 `theme.c` 圆角基础值为 12（面板）/14（Dock）/8（控件）；`taskbar.c`/`sidebar.c` 中硬编码圆角 22/18 改为 `theme_get_radius(RADIUS_PANEL_T)` 令牌查询 |
| 间距网格统一（5.1.1.3） | `theme_get_padding` UNIT=2/SM=6/MD=10/LG=18；`sidebar.c` 硬编码 pad=14/gap=10；`taskbar.c` 硬编码 gap=8/pad=16 | 概念图面板内边距 16~20px、区块间距 12~16px、Dock 图标间距 12~16px；现有间距部分硬编码且未走令牌 | 调整 `theme.c` 间距基础值 MD=14/LG=18/PANEL=16；`sidebar.c`/`taskbar.c` 中硬编码 pad/gap 改为 `theme_get_padding(PADDING_PANEL/PADDING_MD)` 令牌查询 |
| Dock 图标去重（G01） | `taskbar.c` 固定项 `g_dock[7]` + 运行中应用循环分别绘制 | 固定项与运行中应用未去重合并，导致同一应用出现两次（如文件管理器、显示器图标） | 重构 `taskbar_draw` 为"去重合并"算法：构建 `dock_item_t merged[]`，固定项与运行项按 `app_ref` 去重并集，运行项覆盖固定项的 running/focused 状态；`taskbar_hit_action` 同步走合并后列表 |
| Dock 运行指示对所有运行中应用生效（G12） | `taskbar.c` 仅焦点应用绘制 `active` 指示点 | 概念图要求所有运行中应用均有运行指示，焦点应用额外高亮 | `taskbar_draw` 合并循环中：`running` 应用绘制底部小圆点指示，`focused` 应用额外绘制高亮背景 |
| 控制面板用户卡精简（G04/G05） | `sidebar.c` 用户卡含头像+用户名+时钟+在线+日期(含星期)+展开箭头 | 概念图用户卡仅头像+用户名+在线绿点+展开箭头；时间信息与顶栏重复 | `sidebar_draw` 用户卡移除 `clk`/`dfull`/`dbrev` 时钟与日期绘制，仅保留头像+用户名+在线绿点+展开箭头；时间信息统一由顶栏承载 |
| 控制面板默认呈现（G03） | `sidebar_init` 设 `g_target=g_open=0`，面板初始收起 | 概念图右侧面板为可见状态；现有初始收起无法对照 | `sidebar_init` 改为 `g_target=1`（默认展开），首次进入桌面即呈现面板；保留用户手动收起后记忆状态 |
| 进度条数值与视觉一致（G10） | `sidebar.c` `bar()` 中 `if (fw < 6) fw = 6;` 强制最小可视宽度 | 小百分比（如 5%）视觉占比被放大至 6px，与数值失真 | `bar()` 移除最小可视宽度逻辑，`fw = w * pct / 100` 直接按比例填充；极小百分比允许窄条或仅绘制边框 |
| Toggle 开关联动功能状态（G11/G13） | `sidebar.c` `g_wifi/g_bt/g_night` 仅本地状态，不联动系统；`g_night=0` 显示"夜间模式关闭"但系统默认深色主题，语义矛盾 | 概念图要求 Toggle 切换实际功能状态；夜间模式与深色主题语义一致 | `sidebar_on_click` 快捷操作区：Wi-Fi 切换 `g_wifi` 并更新网络状态显示；夜间模式切换调用 `theme_set_mode(g_night ? THEME_MODE_DARK : THEME_MODE_LIGHT)`，并令 `g_night` 与 `theme_get_mode()==THEME_MODE_DARK` 同步；文案改为"深色模式"避免语义矛盾 |
| 设置项真实生效（G14） | `wm.c` `d_settings()` "深色主题""桌面动画"为硬编码文本"开启"，不驱动主题/动画 | 概念图要求设置项真实驱动系统主题与动画开关 | `d_settings` 改为可交互控件：使用 `control_t` 复选框/开关，`on_change` 回调分别调用 `theme_set_mode` 与 `anim_set_enabled`；状态文本由 `theme_get_mode()`/`anim_get_enabled()` 推导 |
| 窗口动画接入（G15） | `wm.c` 窗口开/关/最小化/还原/最大化均为即时切换，未调用 `anim_create` | 概念图要求窗口操作接入 100~250ms 过渡动画 | `wm.c` `close_app`/最小化/还原/最大化分支调用 `anim_create(ANIM_WINDOW_OPEN/CLOSE/MINIMIZE/RESTORE, theme_get_anim_duration(ANIM_WINDOW_T))`；`wm_draw_window` 按 `anim_get_progress` 插值缩放/淡入；动画关闭时即时切换 |
| 事件队列主循环接入（G16） | `wm.c` 主循环 `wm_demo_run` 已 `event_queue_init` 但未调用 `event_queue_poll_from_drivers`/`event_queue_dispatch`，仍直接 `mouse_get/kb_poll` | 事件队列已实现但主循环未使用，为死代码 | `wm_demo_run` 主循环改为：每帧 `event_queue_poll_from_drivers()` 采集入队，`event_queue_dispatch()` 按优先级分发；`event_queue_dispatch` 实现优先级分发逻辑（上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面），替换现有内联处理 |
| safe_callback 主循环接入（G16） | `wm.c` 主循环直接调用 `a->draw/on_key/on_mouse/on_tick/on_rmouse`，未走 `safe_callback_*` | 回调隔离已实现但主循环未使用，单个应用回调异常会崩溃整个桌面 | `wm.c` 主循环中所有 `a->draw/on_key/on_mouse/on_tick/on_rmouse` 调用替换为 `safe_callback_draw/on_key/on_mouse/on_tick/on_rmouse`；`wm_draw_all` 全屏绘制回调中窗口绘制亦走 `safe_callback_draw` |
| 背景窗口弱化（G20） | `window.c` `wm_draw_window` 失焦时标题栏渐变向面板色靠拢，已有弱化 | 概念图要求背景窗口标题栏变暗、阴影收敛；现有弱化程度不足 | `wm_draw_window` 失焦分支：标题栏明度再降 15%、阴影偏移减半、边框改用 `COLOR_BORDER`（非 `COLOR_BORDER_FOCUS`）；聚焦窗口阴影偏移加倍 |
| 旧控件硬编码色值清理（G21） | `gui.c` `gui_title_bar/gui_status_bar/gui_textbox/gui_dialog_form` 使用 `COL_TITLEBG/COL_LBLUE/COL_PANEL/COL_FIELD` 等硬编码 | 通用控件层未统一走 Theme 令牌，与 `control.c` 新控件不一致 | `gui.c` 所有硬编码 `COL_*` 替换为 `theme_get_color_idx(COLOR_*)` 对应令牌；`gui_dialog_form/gui_dialog_confirm` 内 `kb_wait()` 阻塞循环改为走事件队列（或保留阻塞但绘制走令牌） |
| 编译器运行呈现修复（G17） | `mp_entry.c` `mp_fsos_run` 进入 REPL 前 `vga_clear(COL_BLACK)` + `fsos_repl()` 全屏文本模式 | 运行 Python 时进入全屏文本呈现，文字扭曲、拉伸、扫描线失真，不可辨认；绕过 WM 脏区裁剪直写后台缓冲 | `mp_entry.c` 移除 `vga_clear(COL_BLACK)` 与全屏 `fsos_repl()`；REPL 输出经 `console_emit` 缓冲，由 DevStudio 输出面板或终端窗口 `console_drain` 回填至图形化输出区域；`lang.c` `py_run` 统一走 `mp_fsos_run_str` 或新增 `mp_fsos_run_buffered` 接口，禁止全屏文本直写 |
| 文字截断修复（G18） | 多处提示/状态文字使用 `cjk_text` 直绘，未走 `cjk_ui_text_ellipsis` | 如 "Esc / Ctr"、"…clo" 类截断；底部快捷键提示超宽 | 所有界面文字绘制改为 `cjk_ui_text_ellipsis`（带省略号）；底部快捷键提示按可用宽度截断或换行；`devstudio.c` 状态栏快捷键提示按窗口宽度截断 |
| 登录界面图形化改造（G22~G29） | `app.c` `screen_login/draw_login_list` 终端风格 TUI：卡片宽高硬上限 250/176、纯键盘 `kb_wait`、密码框仅提示文字、品牌标识弱 | 概念图要求现代图形化登录卡片：自适应尺寸、鼠标/触屏可操作、密码输入框视觉反馈、焦点环、品牌标识强化 | 重构 `screen_login` 为图形化事件驱动：卡片尺寸由分辨率与令牌推导（`card_w = VGA_W * 3 / 8`，钳制最小/最大）；密码阶段绘制输入框+聚焦环+光标；增加鼠标命中与点击；品牌标识用强调蓝徽标+品牌名+版本号；底部提示行与登录按钮分离排布 |
| 登录界面接入事件队列与鼠标 | `app.c` `screen_login` 仅 `kb_wait()` 消费键盘，无鼠标/触屏 | spec 5.10.1.10 要求鼠标点击选择用户/点击登录/点击密码框 | `screen_login` 主循环改为 `event_queue_poll_from_drivers` + `event_queue_pop`，处理 `EV_MOUSE_LEFT`（命中用户项/登录按钮/密码框）与 `EV_KEY`（键盘导航）；命中区域与绘制几何共用 `login_measure()` 推导 |

### 1.1.3 需要新增的功能或接口

以下需求在存量代码中完全没有对应实现，需新增。

**毛玻璃质感模块（G09）**
- `gfx_blur_rgb(x0, y0, x1, y1, radius)`：对指定区域执行盒式模糊（LFB 路径）
- `theme_get_blur_radius(void) -> int`：查询毛玻璃模糊半径令牌（按性能档返回 0/4/8）
- `compositor_snapshot_backdrop(x0, y0, x1, y1, dst)`：快照背景区域供毛玻璃合成
- 依赖：`gfx.h`（已有 `gfx_fill_rgb_alpha`，新增模糊原语）、`theme_api.h`
- 降级：8bpp 或性能不足时 `theme_get_blur_radius` 返回 0，退化为半透明纯色

**窗口动画状态机（G15 扩展）**
- `wm_anim_t` 结构：`anim_id_t anim_id; int from_x, from_y, from_w, from_h; int to_x, to_y, to_w, to_h;`
- `wm_window_anim_begin(app_t* a, anim_type_t type, int to_x, int to_y, int to_w, int to_h)`：启动窗口动画并记录起止几何
- `wm_window_anim_get_geom(app_t* a, int* x, int* y, int* w, int* h)`：按 `anim_get_progress` 插值返回当前帧几何
- 依赖：`animation.h`、`window.h`

**事件队列优先级分发器（G16 扩展）**
- `event_handler_t` 类型：`int (*fn)(const gui_event_t* ev)`，返回 1=已消费
- `event_queue_register_handler(event_priority_t prio, event_handler_t fn)`：注册优先级处理器
- `event_priority_t` 枚举：`PRIO_CTX_MENU > PRIO_START_MENU > PRIO_TASKBAR > PRIO_WINDOW > PRIO_DESKTOP`
- `event_queue_dispatch` 实现：按优先级依次调用已注册处理器，直至某处理器返回 1
- 依赖：`event_queue.h`

**设置界面可交互控件（G14 扩展）**
- `settings_model_t` 结构：`theme_mode_t theme; int anim_enabled; int wifi; int bluetooth;`
- `settings_model_get/settings_model_set`：读写设置模型，`set` 触发 `theme_set_mode`/`anim_set_enabled`/全屏脏
- `settings_draw(int x, int y, int w, int h, control_t* controls, int n)`：绘制设置项为可交互控件
- 依赖：`control.h`、`theme_api.h`、`animation.h`

**登录界面几何与命中（G22~G29 扩展）**
- `login_layout_t` 结构：`int card_x, card_y, card_w, card_h; int brand_y, list_y, list_h, pass_y, btn_y, tip_y; int item_h, item_gap;`
- `login_measure(login_layout_t* L)`：按分辨率与令牌推导登录卡片几何（`card_w = clamp(VGA_W*3/8, 280, VGA_W-80)`，`card_h` 由内容推导）
- `login_hit_test(login_layout_t* L, int mx, int my, login_hit_t* out)`：命中测试，`login_hit_t` 枚举品牌/用户项/密码框/登录按钮/底部提示/外部
- `login_draw_brand(int x, int y, int w)`：绘制品牌标识（强调蓝徽标 + "FSOS" 品牌名 + "v0.2" 版本号）
- 依赖：`theme_api.h`、`event_queue.h`、`user.h`（`user_get/user_count/user_verify`）

## 1.2 存量功能详细分析

### 1.2.1 Theme API（theme.c / theme_api.h）

**接口契约**：
- `theme_init(int is_lfb, int scale)`：初始化，设置显示路径与缩放因子，默认深色主题
- `theme_get_color(color_token_t id) -> uint32_t`：LFB 返回 `0x00RRGGBB`，8bpp 返回调色板索引
- `theme_get_color_idx(color_token_t id) -> uint8_t`：始终返回调色板索引（LFB 量化至 `COL_UI_BASE + id`）
- `theme_get_radius/padding/font_w/font_h/shadow_*/anim_duration`：按 `g_sf` 缩放返回
- `theme_set_mode(theme_mode_t mode)`：切换主题，需调用方标记全屏脏

**业务规则**：
- 令牌表为静态数组，按 `g_theme_mode` 与 `g_is_lfb` 二维选择
- 8bpp 降级复用既有 `COL_*`（0..31）+ `COL_UI_*`（160..165）调色板
- 圆角/间距基础值在 `theme.c` 内硬编码，按 `g_sf` 缩放

**约束**：
- `theme.h` 中 `RADIUS_WINDOW/PANEL/CTRL`、`GRID_*`、`SHADOW_*` 等宏已委托至 `theme_get_*` 函数调用，**不能在数组大小/switch-case 等需要编译期常量表达式处使用**
- `THEME_SCALE` 与 `THEME_SF` 保留为运行时表达式（`gfx_font_scale()` / `theme_get_scale_factor()`），同样不能用于编译期常量上下文
- 主题切换后需调用方（`wm.c` 主循环）标记全屏脏并重绘

**扩展点**：
- 令牌表为静态数组，修改令牌值即可全局生效
- 新增令牌类别需扩展 `color_token_t/radius_token_t/padding_token_t` 枚举与对应表

### 1.2.2 合成器与脏区域（compositor.c）

**接口契约**：
- `compositor_init(draw_callback_t draw_all)`：注册全屏绘制回调
- `compositor_invalidate(x, y, w, h)`：标记矩形脏（钳制至屏幕，超限退化为全屏）
- `compositor_compose()`：合成脏区域（合并后遍历调用 `draw_all(region)`）
- `compositor_flip()`：翻页上屏

**业务规则**：
- 脏区域上限 32，超限退化为全屏重绘
- 相邻合并：间距 ≤ 20px 的脏区域合并为一个
- 全屏脏标记 `g_full_invalidate` 优先，跳过局部脏列表

**约束**：
- 绘制回调需支持 `region=NULL`（全屏）与 `region=&rect`（局部）两种模式
- 局部绘制需配合 `gfx_clip_*` 裁剪，避免绘制到脏区域外

**扩展点**：
- 脏区域列表容量可调整（`DIRTY_REGION_MAX`）
- 合并策略可调整（间距阈值）

### 1.2.3 事件队列（event_queue.c）

**接口契约**：
- `event_queue_push(const gui_event_t* ev)`：入队（满时丢弃最旧）
- `event_queue_pop(gui_event_t* out) -> int`：出队
- `event_queue_poll_from_drivers() -> int`：从 `mouse_get/kb_poll` 采集原始事件入队
- `event_queue_dispatch()`：**当前为空实现（TODO），仅清空队列**

**业务规则**：
- 环形缓冲，容量 64
- 鼠标移动/左键/右键边沿检测，键盘 `kb_poll`
- 事件含 `type/x/y/key/pressed/timestamp`

**约束**：
- `event_queue_dispatch` 未实现优先级分发，主循环 `wm_demo_run` 仍直接 `mouse_get/kb_poll` 同步处理
- 高频鼠标移动需节流合并（当前未实现，每次移动都入队）

**扩展点**：
- `event_queue_dispatch` 可扩展为按优先级调用已注册处理器
- 可增加 `event_queue_register_handler` 注册接口

### 1.2.4 safe_callback（safe_callback.c）

**接口契约**：
- `safe_callback_draw/on_key/on_mouse/on_tick/on_rmouse`：包装 `app_t` 五回调
- 调用前检查 `app_valid`（非 NULL + open + !minimized），调用后检查状态一致

**业务规则**：
- 采用返回值检查方案（裸机 setjmp 不可靠）
- `safe_callback_draw` 调用后若 `app->open=0`（应用自行关闭），由调用方处理脏标记

**约束**：
- 主循环 `wm_demo_run` 当前**未使用** `safe_callback_*`，仍直接调用 `a->draw/on_key/...`
- 回调异常（如空指针、越界）仍会崩溃，safe_callback 仅防无效 app 状态

**扩展点**：
- 可增加回调耗时统计（`get_ticks` 前后差值）
- 可增加回调异常计数与自动关闭阈值

### 1.2.5 动画系统（animation.c）

**接口契约**：
- `anim_create(anim_type_t type, int duration_ms) -> anim_id_t`：创建实例（池满返回 `ANIM_INVALID`）
- `anim_tick() -> int`：每帧推进，返回是否有活跃动画
- `anim_get_progress(anim_id_t id) -> int`：返回 0..1000 定点数（ease-out 缓动）
- `anim_set_enabled(int enabled)`：全局开关（禁用时所有动画立即完成）

**业务规则**：
- 实例池容量 16，溢出返回 `ANIM_INVALID`
- 时长钳制至 100..250ms
- ease-out 缓动：`progress = 1 - (1-t)^2`，定点数实现

**约束**：
- 动画推进需主循环每帧调用 `anim_tick`
- `anim_get_progress` 对非活跃/无效实例返回 1000（完成态）
- 全局禁用时 `anim_create` 返回 `ANIM_INVALID`

**扩展点**：
- 可增加动画类型（如 `ANIM_PANEL_SLIDE`、`ANIM_LOGIN_FADE`）
- 可增加回调式动画完成通知

### 1.2.6 窗口管理器（window.c / wm.c）

**接口契约**：
- `app_t` 结构：`name/x/y/w/h/open/minimized/maximized/ox/oy/ow/oh/z` + 五回调
- `wm_draw_window(app_t* a, int focused)`：绘制窗口（圆角+标题栏+按钮+阴影+客户区）
- `wm_hit_test(app_t* a, int mx, int my, int* what)`：命中测试（HT_CLOSE/MAX/MIN/TITLE/CLIENT）
- `wm_session_reset()`：会话重置（关闭所有窗口、重置焦点/布局/状态）

**业务规则**：
- 窗口绘制：阴影 → 主体 → 标题栏渐变 → 边框 → 按钮 → 标题文字 → 客户区
- 聚焦/失焦：边框色、标题栏明度、阴影强度差异
- 最大化：圆角退化为 0、无阴影、填满工作区
- 会话重置：关闭所有窗口、重置 `g_maxz/g_focus/g_drag/g_start_open/g_ctx_open/g_sel_icon` 等

**约束**：
- `app_t` 回调契约签名不变（`draw(int x,int y,int w,int h)` 等）
- 主循环 `wm_demo_run` 直接调用 `a->draw/on_key/on_mouse/on_tick/on_rmouse`，未走 `safe_callback_*`
- 窗口开/关/最小化/还原/最大化均为即时切换，未接入动画
- `wm_demo_run` 已初始化 `event_queue_init/anim_init/compositor_init`，但主循环未使用事件队列

**扩展点**：
- 可增加 `wm_window_anim_begin/get_geom` 动画状态机
- 可增加 `wm_resize_window` 边缘缩放（当前仅最大化/还原）

### 1.2.7 控制面板（sidebar.c）

**接口契约**：
- `sidebar_init/set_open/toggle/is_open`：生命周期
- `sidebar_draw(int mx, int my)`：绘制（含动画插值 `prog()`）
- `sidebar_on_click(int mx, int my) -> int`：命中处理（返回 1=消费）

**业务规则**：
- 几何由 `cc_measure` 推导（宽松档/紧凑档），绘制与命中共用
- 用户卡：头像+用户名+时钟+在线+日期+三动作按钮（切换用户/锁定/电源）
- 系统信息：内存/磁盘（数值+进度条）+网络
- 快捷操作：Wi-Fi/蓝牙/夜间模式 Toggle
- 磁盘统计缓存，仅初始化/展开时刷新

**约束**：
- `g_wifi/g_bt/g_night` 仅本地状态，不联动系统主题/网络
- 用户卡含时钟+日期，与顶栏时间信息重复
- 进度条 `bar()` 强制最小可视宽度 `if (fw < 6) fw = 6`，导致小百分比失真
- 卡片圆角硬编码 18，未走 `theme_get_radius`

**扩展点**：
- 可增加 `sidebar_set_night_mode` 联动 `theme_set_mode`
- 可增加 `sidebar_get_settings` 暴露 Toggle 状态供设置界面同步

### 1.2.8 登录界面（app.c）

**接口契约**：
- `screen_login()`：登录主循环（内部 `for(;;)` + `kb_wait()`）
- `draw_login_list(int sel, int state, int passlen, const char* msg)`：绘制登录卡片
- `app_run()`：应用主入口，`PSBX_AUTO_DESKTOP=1` 时跳过登录直接进桌面

**业务规则**：
- 卡片尺寸：`card_w = VGA_W >= 380 ? 250 : VGA_W - 36`，`card_h = SCREEN_H >= 235 ? 176 : SCREEN_H - 34`，硬上限 250/176
- 用户列表：`user_count()` 遍历，选中态高亮背景
- 密码输入：`state==1` 时显示 `*` 掩码，`state==0` 时显示"按 Enter 输入密码"提示
- 登录按钮：强调色圆角 + "登录"文字
- 底部提示："Up/Down 选择   Enter 确认   Esc 返回"
- 键盘：`KEY_UP/DOWN` 选择用户，`KEY_ENTER` 进入密码/提交，`KEY_ESC` 返回，`KEY_BS` 退格

**约束**：
- 仅消费键盘事件（`kb_wait()`），无鼠标/触屏支持
- 卡片宽高硬上限，高分屏下卡片过小
- 密码输入框仅提示文字，无输入框视觉/聚焦环/光标
- 底部提示行与登录按钮同处卡片底部，间距不足
- 品牌标识"FSOS" + "v0.2" 分离，无品牌色强化
- 选中态仅背景色，无焦点环
- `user_verify(sel, pass)` 鉴权语义不变（兼容性红线）

**扩展点**：
- 可增加 `login_measure/login_hit_test` 几何与命中
- 可增加 `login_draw_brand` 品牌标识
- 可改为事件驱动（`event_queue_poll_from_drivers` + `event_queue_pop`）

### 1.2.9 编译运行链路（lang.c / module.c / mp_entry.c）

**接口契约**：
- `lang_launch(const char* name, const char* src, const char* proc_name) -> int`：按语言名分派
- `py_run(src, proc_name)`：`src` 非空走 `mp_fsos_run_str`，空走 `mp_fsos_run(MP_MODE_REPL)`
- `mod_load_run(which, src, proc_name)`：C/C++/Java 模块加载执行
- `console_emit/drain/clear`：输出缓冲

**业务规则**：
- Python：`mp_fsos_run` 初始化运行时 → `fsos_repl()` 全屏文本 REPL
- C/C++/Java：`do_load` 从磁盘 LBA 读入模块 → 跳入入口执行 → 清零释放
- 输出经 `console_emit` 写入串口镜像 + 滚动缓冲，由 GUI 终端/DevStudio 输出面板 `console_drain` 回填

**约束**：
- `mp_fsos_run` 进入 REPL 前 `vga_clear(COL_BLACK)` 清屏，直写后台缓冲，绕过 WM 脏区裁剪
- `fsos_repl()` 使用 VGA 文本控制台绝对坐标，全屏文本模式，文字扭曲/拉伸/扫描线失真
- `mod_load_run` 有 10 秒执行预算（`g_exec_deadline`），超时由模块内 `sc_poll` 终止
- `lang_launch` 登记进程（`proc_add`），退出释放（`proc_kill`）

**扩展点**：
- 可新增 `mp_fsos_run_buffered` 接口，REPL 输出仅走 `console_emit` 缓冲，不进全屏文本
- 可增加运行状态回调（开始/结束/超时）供界面反馈
---

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

本特性为收敛式对齐，不新增外部交互边界，仅改造既有模块的内部呈现与接入。上下文关系继承 `gui_framework` 已建立的结构，本特性聚焦于"令牌对齐 → 各模块接入 → 主循环启用 → 登录界面图形化 → 编译器呈现修复"五条改造链路。

```plantuml
@startuml
skinparam rectangle {
    BackgroundColor #EEF3FF
    BorderColor #4470C4
}
rectangle "gui_visual_align 改造范围" as SYS #D6E4FF {
    rectangle "Theme 令牌对齐\n(G06/G07/G08)" as Tok
    rectangle "Dock 去重与指示\n(G01/G12)" as Dock
    rectangle "控制面板精简与联动\n(G03/G04/G05/G10/G11/G13)" as Panel
    rectangle "设置项联动\n(G14)" as Set
    rectangle "窗口动画与弱化\n(G15/G20)" as Win
    rectangle "主循环接入队列+隔离\n(G16)" as Loop
    rectangle "编译器呈现修复\n(G17)" as Ide
    rectangle "文字截断与硬编码清理\n(G18/G21)" as Txt
    rectangle "登录界面图形化\n(G22~G29)" as Login
}

rectangle "概念图视觉基准" as Concept
rectangle "显示适配器" as Display
rectangle "输入驱动" as Drv
rectangle "既有 gui_framework\n基础设施" as Base

Concept --> Tok : 基准值
Base --> SYS : 复用 Theme API/合成器/队列/动画/控件
Tok --> Dock : 令牌查询
Tok --> Panel : 令牌查询
Tok --> Login : 令牌查询
Panel --> Set : Toggle 状态联动
Loop --> Dock : 事件分发
Loop --> Panel : 事件分发
Loop --> Win : safe_callback + 动画
Loop --> Login : 事件驱动
Ide --> Display : 图形化输出（禁全屏文本）
Drv --> Loop : 鼠标/键盘事件
SYS --> Display : 合成帧上屏
@enduml
```

### 2.1.2 服务/组件总体架构

本特性不新增独立模块文件，改造均落在既有文件内。新增的辅助类型与函数按职责归入对应文件。

```plantuml
@startuml
skinparam component {
    BackgroundColor #F5F8FF
    BorderColor #4470C4
}
package "令牌层 (改造)" {
    component "theme.c\n令牌表对齐概念图" as ThemeC
    component "theme_api.h\n新增 blur_radius 令牌" as ThemeH
}
package "桌面外壳 (改造)" {
    component "shell.c\n顶栏/图标文字截断" as ShellC
    component "taskbar.c\nDock 去重+运行指示" as TaskbarC
    component "sidebar.c\n面板精简+Toggle 联动" as SidebarC
}
package "窗口管理 (改造)" {
    component "wm.c\n主循环接入队列+隔离\n设置项联动+窗口动画" as WmC
    component "window.c\n背景弱化+动画几何" as WindowC
}
package "编译器 (改造)" {
    component "mp_entry.c\n移除全屏文本" as MpC
    component "lang.c\npy_run 走缓冲" as LangC
    component "devstudio.c\n输出面板文字截断" as DevC
}
package "登录界面 (改造)" {
    component "app.c\nscreen_login 图形化\nlogin_measure/hit/draw_brand" as AppC
}
package "通用控件 (改造)" {
    component "gui.c\n硬编码色值→令牌" as GuiC
}
package "基础设施 (复用)" {
    component "compositor.c" as Comp
    component "event_queue.c\n+优先级分发" as Eq
    component "safe_callback.c" as Sf
    component "animation.c" as Anim
    component "control.c" as Ctrl
}

ThemeC --> ThemeH
WmC --> Eq : 注册处理器
WmC --> Sf : 包装回调
WmC --> Anim : 窗口动画
WmC --> Ctrl : 设置控件
WmC --> Comp : 脏区+合成
SidebarC --> Anim : 面板动画
SidebarC --> ThemeC : Toggle 联动
WindowC --> Anim : 动画插值
AppC --> Eq : 事件驱动
AppC --> ThemeC : 令牌
@enduml
```

### 2.1.3 实现设计文档

#### 2.1.3.1 令牌对齐状态流转

令牌对齐为一次性参数调整，无状态流转。改造后 `theme.c` 深色令牌表对齐概念图基准值：

| 令牌 | 现值 | 概念图基准 | 调整后 |
|:---|:---|:---|:---|
| `COLOR_BG_PANEL` | `0x00112238` | `#1e1e2e` | `0x001e1e2e` |
| `COLOR_ACCENT` | `0x005BC0FF` | `#4a9eff` | `0x004a9eff` |
| `COLOR_HOVER` | `0x001E3A5A` | 槽灰 `#3a3a4e` 系 | `0x003a3a4e` |
| `COLOR_FIELD` | `0x000A1830` | 输入框深色 | `0x00161626` |
| `COLOR_BORDER` | `0x002D4664` | 微弱边界 | `0x00303046` |
| 圆角 `RADIUS_PANEL_T` | 8 | 12~16 | 12 |
| 圆角 `RADIUS_WINDOW_T` | 8 | 12~16 | 12 |
| 间距 `PADDING_MD` | 10 | 12~16 | 14 |
| 间距 `PADDING_LG` | 18 | 12~16 | 18 |
| 间距 `PADDING_PANEL` | 10 | 16~20 | 16 |

8bpp 降级表同步调整至最接近的既有调色板索引（`COL_UI_BG_SOFT`/`COL_ACCENT`/`COL_TASK_HI` 等）。

#### 2.1.3.2 Dock 去重合并流程

```plantuml
@startuml
start
:读取固定项 g_dock[NDOCK];
:读取运行中应用 g_app[NAPP] (open=1);
:构建 merged[] 列表;
:遍历固定项, 加入 merged[];
while (遍历运行中应用?) : 有未处理运行项
    if (该应用 app_ref 已在 merged?) then (是)
        :更新 merged 项 running=1, focused=(wm_get_focus==i);
    else (否)
        :追加至 merged, running=1, focused=(wm_get_focus==i);
    endif
endwhile (无未处理)
:按 merged[] 绘制 Dock;
:running 项绘制底部运行指示点;
:focused 项额外绘制高亮背景;
:hit_action 按 merged[] 命中;
stop
@enduml
```

**关键决策**：固定项与运行项的 `app_ref` 映射需建立对应表。`g_dock[7]` 中 action 字段（0/6/ACT_TERMINAL/4/3/7/5）与 `g_app[]` 下标的对应关系需在 `taskbar.c` 内显式声明（如 `dock_app_ref(int dock_idx) -> int app_idx`）。

#### 2.1.3.3 控制面板 Toggle 联动状态机

```plantuml
@startuml
state "面板收起" as Collapsed
state "面板展开" as Expanded
state "Toggle: Wi-Fi" as Wifi
state "Toggle: 蓝牙" as Bt
state "Toggle: 深色模式" as Night

Collapsed --> Expanded : 点击托盘区\nsidebar_set_open(1)
Expanded --> Collapsed : 点击收起/外部\nsidebar_set_open(0)

Expanded --> Wifi : 点击 Wi-Fi Toggle
Wifi --> Expanded : g_wifi=!g_wifi\n更新网络状态显示

Expanded --> Bt : 点击蓝牙 Toggle
Bt --> Expanded : g_bt=!g_bt

Expanded --> Night : 点击深色模式 Toggle
Night --> Expanded : g_night=!g_night\ntheme_set_mode(g_night ? DARK : LIGHT)\ncompositor_invalidate_all()
@enduml
```

**关键决策**：`g_night` 与 `theme_get_mode()` 必须保持同步。`sidebar_init` 时 `g_night = (theme_get_mode() == THEME_MODE_DARK)`。文案改为"深色模式"（而非"夜间模式"）避免与系统默认深色主题语义矛盾。

#### 2.1.3.4 主循环事件队列接入流程

```plantuml
@startuml
start
:wm_demo_run 初始化\ntheme_init/compositor_init/event_queue_init/anim_init;
:注册优先级处理器\nctx_menu > start_menu > taskbar > window > desktop;
repeat
    :event_queue_poll_from_drivers();\n采集鼠标/键盘入队;
    :event_queue_dispatch();\n按优先级分发至处理器;
    :anim_tick();\n推进动画;
    :rtc_update();\n推进时钟;
    :脏帧判定\n(structural/moved/rtc/anim);
    if (有脏区?) then (是)
        :compositor_compose();\n合成脏区;
        :compositor_flip();\n翻页上屏;
    else (否)
        :跳过重绘;
    endif
    :hlt 等待下一中断;
repeat while (未退出?)
stop
@enduml
```

**关键决策**：
- 优先级分发器替换现有 `wm_demo_run` 内联的 `sidebar_on_click`/`ctx_hit`/`startmenu`/`taskbar_hit_action`/`win_hit`/`icon_hit` 处理逻辑，改为各模块注册 `event_handler_t` 回调
- `safe_callback_*` 包装用于窗口绘制（`wm_draw_all` 中）与窗口事件处理（`PRIO_WINDOW` 处理器内）
- 高频鼠标移动节流：`event_queue_poll_from_drivers` 中连续 `EV_MOUSE_MOVE` 仅保留最新一个

#### 2.1.3.5 窗口动画接入流程

```plantuml
@startuml
state "窗口常态" as Normal
state "打开动画中" as Opening
state "关闭动画中" as Closing
state "最小化动画中" as Minimizing
state "还原动画中" as Restoring
state "窗口关闭" as Closed

[*] --> Normal : 创建窗口\nanim_create(ANIM_WINDOW_OPEN)
Normal --> Opening : anim_create(ANIM_WINDOW_OPEN)
Opening --> Normal : 动画完成
Normal --> Closing : close_app\nanim_create(ANIM_WINDOW_CLOSE)
Closing --> Closed : 动画完成
Normal --> Minimizing : 最小化\nanim_create(ANIM_WINDOW_MINIMIZE)
Minimizing --> Normal : anim 完成或取消
Normal --> Restoring : 还原\nanim_create(ANIM_WINDOW_RESTORE)
Restoring --> Normal : 动画完成

note right of Normal : wm_draw_window 按\nanim_get_progress 插值\n几何（缩放/淡入）
note right of Closing : 动画期间窗口仍绘制\n按 progress 缩小+淡出
@enduml
```

**关键决策**：
- 动画期间窗口几何由 `wm_window_anim_get_geom` 插值返回，`wm_draw_window` 使用插值几何而非 `a->x/y/w/h`
- 动画关闭（`anim_get_enabled()==0`）时 `anim_create` 返回 `ANIM_INVALID`，`wm_window_anim_get_geom` 直接返回 `a->x/y/w/h`，即时切换
- 动画期间标记窗口区域脏（`compositor_invalidate`），动画结束停止标记

#### 2.1.3.6 编译器呈现修复流程

```plantuml
@startuml
start
:用户在 DevStudio/终端发起运行;
:lang_launch(lang, src, name);
if (lang == "Python") then (是)
    :py_run(src, name);
    if (src 非空?) then (是)
        :mp_fsos_run_str(src);\n运行源码;
    else (否)
        :mp_fsos_run_buffered();\nREPL 输出走 console_emit;
    endif
else (否)
    :mod_load_run(lang, src, name);\nC/C++/Java 模块执行;
endif
:console_drain(output);\n取出输出缓冲;
:回填至 DevStudio 输出面板\n或终端输出区;
:界面保持图形化呈现;
stop
@enduml
```

**关键决策**：
- `mp_entry.c` `mp_fsos_run` 移除 `vga_clear(COL_BLACK)` 与 `fsos_repl()` 全屏文本调用
- 新增 `mp_fsos_run_buffered()`：REPL 输入经 `console_emit` 缓冲，由终端窗口 `console_drain` 回填至图形化输出区；REPL 退出由特定按键（Ctrl+D）触发
- `lang.c` `py_run` 中 `mp_fsos_run(MP_MODE_REPL)` 改为 `mp_fsos_run_buffered()`
- 保留 `mp_fsos_run_str` 用于 DevStudio 运行 `.py` 文件（已有缓冲机制）

#### 2.1.3.7 登录界面图形化改造流程

```plantuml
@startuml
start
:screen_login 初始化\nsel=0, state=0(选择用户), passlen=0;
:login_measure(&L);\n按分辨率与令牌推导卡片几何;
repeat
    :login_draw(L, sel, state, passlen, msg);\n绘制品牌+用户列表+密码框+按钮+提示;
    :event_queue_poll_from_drivers();\n采集鼠标/键盘;
    :event_queue_pop(&ev);
    if (ev.type == EV_KEY?) then (是)
        if (state == 0) then (选择用户)
            :↑↓ 移动 sel, Home/End 跳首尾\nEnter 进入密码阶段;
        else (输入密码)
            :字符追加 pass[], BS 退格\nEnter 提交, Esc 返回选择;
        endif
    else (鼠标)
        :login_hit_test(L, ev.x, ev.y, &hit);
        if (hit == 用户项?) then (是)
            :sel = hit.idx, state=0;
        elseif (hit == 登录按钮?) then (是)
            :提交登录;
        elseif (hit == 密码框?) then (是)
            :state=1, 聚焦密码框;
        endif
    endif
    if (提交登录?) then (是)
        :user_verify(sel, pass);
        if (校验成功?) then (是)
            :g_session = sel;\nreturn;
        else (否)
            :msg = "密码错误";\nstate=0, passlen=0;
        endif
    endif
repeat while (未登录成功?)
stop
@enduml
```

**关键决策**：
- 卡片尺寸由分辨率推导：`card_w = clamp(VGA_W * 3 / 8, 280, VGA_W - 80)`，`card_h` 由内容（品牌+列表+密码框+按钮+提示）推导，不再硬上限 250/176
- 密码输入阶段绘制输入框（`COLOR_FIELD` 底 + `COLOR_BORDER_FOCUS` 聚焦环 + 光标块）
- 品牌标识：强调蓝徽标方块 + "FSOS" 品牌名（白色加粗）+ "v0.2" 版本号（次文字色），位置在卡片顶部居中
- 底部提示行与登录按钮分离：按钮在密码框下方（间距 `PADDING_MD`），提示行在卡片底部（与按钮间距 `PADDING_LG`）
- 焦点环：选中用户项/密码框/登录按钮绘制 `COLOR_BORDER_FOCUS` 描边，与选中态背景可区分
- `user_verify` 鉴权语义不变，密码掩码 `*` 不变（兼容性红线）

## 2.2 接口设计

### 2.2.1 总体设计

本特性接口分为三类：
1. **令牌查询扩展**：`theme_get_blur_radius`（新增）
2. **事件队列分发扩展**：`event_queue_register_handler`/`event_queue_dispatch`（实现）
3. **登录界面辅助**：`login_measure`/`login_hit_test`/`login_draw_brand`（新增，`app.c` 内 static）

接口变更策略：
- `app_t` 回调契约签名**不变**（兼容性红线）
- `theme_api.h` 公开接口**只新增不修改**（令牌表值调整在 `theme.c` 内部）
- `event_queue.h` 公开接口**只新增不修改**（`dispatch` 从空实现变为完整实现）

| 接口分类 | 接口名 | 所在文件 | 稳定性 |
|:---|:---|:---|:---|
| 令牌查询 | `theme_get_blur_radius` | `theme_api.h` / `theme.c` | 实验 |
| 事件分发 | `event_queue_register_handler` | `event_queue.h` / `event_queue.c` | 稳定 |
| 事件分发 | `event_queue_dispatch`（实现） | `event_queue.h` / `event_queue.c` | 稳定 |
| 窗口动画 | `wm_window_anim_begin` | `window.h` / `window.c` | 实验 |
| 窗口动画 | `wm_window_anim_get_geom` | `window.h` / `window.c` | 实验 |
| 设置模型 | `settings_model_get` / `settings_model_set` | `wm.c`（static） | 内部 |
| 登录几何 | `login_measure` | `app.c`（static） | 内部 |
| 登录命中 | `login_hit_test` | `app.c`（static） | 内部 |
| 登录品牌 | `login_draw_brand` | `app.c`（static） | 内部 |
| 毛玻璃原语 | `gfx_blur_rgb` | `gfx.h` / `gfx.c` | 实验 |

### 2.2.2 接口清单

#### 2.2.2.1 theme_get_blur_radius

```c
// 查询毛玻璃模糊半径。返回 0 表示降级为半透明纯色。
// 决策依据: LFB 且性能档允许时返回 8, 否则返回 0。
int theme_get_blur_radius(void);
```

- **业务说明**：供 Dock/面板/登录卡片毛玻璃合成使用。LFB 真彩且 `gfx_font_scale() >= 2` 时返回 8，否则返回 0。
- **前置条件**：`theme_init` 已调用。
- **后置条件**：无状态变更。
- **异常映射**：无异常。
- **调用示例**：
```c
int blur = theme_get_blur_radius();
if (blur > 0) {
    compositor_snapshot_backdrop(x, y, x+w, y+h, backdrop_buf);
    gfx_blur_rgb(x, y, x+w, y+h, blur);
    gfx_fill_rgb_alpha(x, y, x+w, y+h, panel_r, panel_g, panel_b, 180);
} else {
    gfx_fill_rgb_alpha(x, y, x+w, y+h, panel_r, panel_g, panel_b, 200);
}
```

#### 2.2.2.2 event_queue_register_handler / event_queue_dispatch

```c
typedef enum {
    PRIO_CTX_MENU = 0,    // 上下文菜单（最高）
    PRIO_START_MENU,      // 开始菜单
    PRIO_TASKBAR,         // 任务栏/Dock
    PRIO_WINDOW,          // 窗口
    PRIO_DESKTOP,         // 桌面（最低）
    PRIO_COUNT
} event_priority_t;

typedef int (*event_handler_fn)(const gui_event_t* ev);  // 返回 1=已消费

// 注册优先级处理器。prio 范围内同一优先级仅保留最后注册的处理器。
void event_queue_register_handler(event_priority_t prio, event_handler_fn fn);

// 按优先级分发队列中所有事件。依次调用已注册处理器，直至某处理器返回 1。
// 分发完成后清空队列。
void event_queue_dispatch(void);
```

- **业务说明**：替换 `wm_demo_run` 内联事件处理逻辑，实现有序缓冲与优先级分发。
- **前置条件**：`event_queue_init` 已调用。
- **后置条件**：队列清空。
- **异常映射**：处理器异常由 `safe_callback` 包装（窗口处理器内）。
- **调用示例**：
```c
// wm_demo_run 初始化时注册
event_queue_register_handler(PRIO_CTX_MENU, ctx_menu_handler);
event_queue_register_handler(PRIO_START_MENU, start_menu_handler);
event_queue_register_handler(PRIO_TASKBAR, taskbar_handler);
event_queue_register_handler(PRIO_WINDOW, window_handler);
event_queue_register_handler(PRIO_DESKTOP, desktop_handler);

// 主循环每帧
event_queue_poll_from_drivers();
event_queue_dispatch();
```

#### 2.2.2.3 wm_window_anim_begin / wm_window_anim_get_geom

```c
typedef struct {
    anim_id_t anim_id;
    int from_x, from_y, from_w, from_h;
    int to_x, to_y, to_w, to_h;
} wm_anim_t;

// 启动窗口动画。type: ANIM_WINDOW_OPEN/CLOSE/MINIMIZE/RESTORE。
// to_x/y/w/h: 目标几何（最小化时为 Dock 图标位置，还原时为原几何）。
// 返回 anim_id，ANIM_INVALID 表示动画禁用或池满（调用方应即时切换）。
anim_id_t wm_window_anim_begin(app_t* a, anim_type_t type,
                                int to_x, int to_y, int to_w, int to_h);

// 按动画进度插值返回当前帧几何。动画未活跃时返回 a->x/y/w/h。
void wm_window_anim_get_geom(app_t* a, int* x, int* y, int* w, int* h);
```

- **业务说明**：供 `wm_draw_window` 与主循环使用，实现窗口开/关/最小化/还原过渡动画。
- **前置条件**：`anim_init` 已调用。
- **后置条件**：动画期间窗口区域标记脏。
- **异常映射**：`ANIM_INVALID` 时即时切换，无异常。
- **调用示例**：
```c
// 最小化
wm_window_anim_begin(a, ANIM_WINDOW_MINIMIZE, dock_x, dock_y, 48, 48);
a->minimized = 1;

// 绘制
int x, y, w, h;
wm_window_anim_get_geom(a, &x, &y, &w, &h);
wm_draw_window_at(a, x, y, w, h, focused);
```

#### 2.2.2.4 login_measure / login_hit_test / login_draw_brand

```c
typedef struct {
    int card_x, card_y, card_w, card_h;
    int brand_y, list_y, list_h, pass_y, btn_y, tip_y;
    int item_h, item_gap;
} login_layout_t;

typedef enum {
    LOGIN_HIT_NONE = 0,
    LOGIN_HIT_USER_ITEM,   // out->idx 为用户下标
    LOGIN_HIT_PASS_FIELD,
    LOGIN_HIT_LOGIN_BTN,
    LOGIN_HIT_OUTSIDE,
} login_hit_kind_t;

typedef struct {
    login_hit_kind_t kind;
    int idx;
} login_hit_t;

// 按分辨率与令牌推导登录卡片几何。
void login_measure(login_layout_t* L);

// 命中测试。
void login_hit_test(const login_layout_t* L, int mx, int my, login_hit_t* out);

// 绘制品牌标识（强调蓝徽标 + "FSOS" + "v0.2"）。
void login_draw_brand(int x, int y, int w);
```

- **业务说明**：供 `screen_login` 图形化改造使用，几何与命中共源。
- **前置条件**：`theme_init` 已调用。
- **后置条件**：无状态变更。
- **异常映射**：无异常。
- **调用示例**：
```c
login_layout_t L;
login_measure(&L);
// 绘制
login_draw_brand(L.card_x, L.brand_y, L.card_w);
// 命中
login_hit_t hit;
login_hit_test(&L, ev.x, ev.y, &hit);
if (hit.kind == LOGIN_HIT_USER_ITEM) { sel = hit.idx; state = 0; }
```

## 2.3 数据模型

### 2.3.1 设计目标

数据模型需支持：
1. **视觉令牌对齐**：令牌表为静态数组，修改即全局生效
2. **Dock 去重合并**：运行时构建 `merged[]` 列表，无持久化
3. **控制面板 Toggle 联动**：`g_night` 与 `theme_get_mode()` 同步
4. **窗口动画**：`wm_anim_t` 瞬态结构，动画完成即失效
5. **事件队列分发**：`event_handler_fn` 注册表，静态数组
6. **登录界面**：`login_layout_t` 瞬态几何，`LoginSession` 状态
7. **兼容性**：`app_t` 结构不变，`UserRec`/`user_verify` 不变

### 2.3.2 模型实现

```plantuml
@startuml
skinparam class {
    BackgroundColor #F5F8FF
    BorderColor #4470C4
}

class DesignToken {
    + category : token_category_t
    +#name : const char*
    + value :#uint32_t
    + fallback : uint32_t
}

class DockItem {
    + app_ref : int
    + running : int
    + focused : int
    + bounds : rect_t
}

class PanelItem {
    + kind : panel_item_kind_t
    + label : const char*
    + state : int
    + bounds : rect_t
}

class WmAnim {
    + anim_id : anim_id_t
    + from_x : int
    + from_y : int
    + from_w : int
    + from_h : int
    + to_x : int
    + to_y : int
    + to_w : int
    + to_h : int
}

class LoginLayout {
    + card_x : int
    + card_y : int
    + card_w : int
    + card_h : int
    + brand_y : int
    + list_y : int
    + list_h : int
    + pass_y : int
    + btn_y : int
    + tip_y : int
    + item_h : int
    + item_gap : int
}

class LoginSession {
    + user_ref : int
    + phase : login_phase_t
    + mask_len : int
    + error : const char*
    + result : login_result_t
}

class SettingsModel {
    + theme : theme_mode_t
    + anim_enabled : int
    + wifi : int
    + bluetooth : int
}

class GuiEvent {
    + type : event_type_t
    + x : int
    + y : int
    + key : int
    + pressed : int
    + timestamp : uint32_t
}

DesignToken "1" --> "COLOR_COUNT" theme_get_color
DockItem "1" --> "NDOCK+NAPP" taskbar_draw
PanelItem "1" --> "5" sidebar_draw
WmAnim "1" --> "NAPP" wm_draw_window
LoginLayout "1" --> "1" login_measure
LoginSession "1" --> "1" screen_login
SettingsModel "1" --> "1" d_settings
GuiEvent "1" --> "64" event_queue
@enduml
```

**对象生命周期**：
- `DesignToken`：静态常量，进程全生命周期
- `DockItem`：`taskbar_draw` 内栈上数组，每帧重建
- `PanelItem`：`sidebar_draw` 内栈上，每帧重建
- `WmAnim`：`window.c` 内 `static wm_anim_t g_wm_anim[NAPP]`，动画完成时 `anim_id=ANIM_INVALID`
- `LoginLayout`：`screen_login` 内栈上，每次绘制前 `login_measure` 推导
- `LoginSession`：`screen_login` 内局部变量，登录成功即销毁
- `SettingsModel`：`wm.c` 内 `static settings_model_t g_settings`，进程全生命周期
- `GuiEvent`：`event_queue.c` 内环形缓冲，入队/出队

**持久化策略**：
- 本特性无新增持久化需求。设置模型（`SettingsModel`）当前会话内生效；如需持久化，未来可写入文件系统（本特性不实现）。
- 主题模式/动画开关在 `theme.c`/`animation.c` 内静态状态，重启恢复默认。

**与存量数据兼容**：
- `app_t` 结构不变，`g_app[NAPP]` 数组不变
- `UserRec`/`user_count`/`user_get`/`user_verify` 不变
- `icon_entry_t`/`g_icons`/`g_nicon` 不变（标签"FSOS 应用"已无多余空格，G02 经核实为历史问题，当前已正确）
- `dock_item_t`（`taskbar.c` 内）扩展 `app_ref`/`running`/`focused` 字段

---

# 三、兼容性策略

## 3.1 app_t 回调契约保持

**红线**：`app_t` 结构与回调签名**不可变更**，既有应用（FileMgr/Editor/Terminal/TaskMgr/DevStudio/Settings）不修改业务代码即可在新视觉下运行。

**保障措施**：
1. `app_t` 结构体字段（`name/x/y/w/h/open/minimized/maximized/ox/oy/ow/oh/z` + 五回调）保持不变
2. `safe_callback_draw/on_key/on_mouse/on_tick/on_rmouse` 包装函数签名与原回调一致，主循环替换为安全包装后，应用无感知
3. 窗口动画通过 `wm_window_anim_get_geom` 插值几何传给 `wm_draw_window`，`app_t::draw` 回调仍接收 `(x, y, w, h)` 客户区几何，应用绘制逻辑不变
4. 事件队列分发器调用窗口处理器时，处理器内部调用 `safe_callback_on_key/on_mouse`，对应用而言仍是 `on_key(k)`/`on_mouse(x, y, ldown)` 调用，签名不变

**验证**：改造后既有应用（终端、文件管理器、编辑器、任务管理器、DevStudio）在桌面中正常运行，快捷键语义不变。

## 3.2 旧 GUI API 兼容层

**`gui.c` 旧控件**（`gui_title_bar/gui_status_bar/gui_button/gui_textbox/gui_dialog_form/gui_dialog_confirm`）被 `control.c` 新控件系统取代，但 `gui.c` 函数仍被 `app.c`（用户管理界面）等调用。

**保障措施**：
1. `gui.c` 函数签名**不变**，内部实现将硬编码 `COL_*` 替换为 `theme_get_color_idx(COLOR_*)` 令牌查询
2. `gui_dialog_form/gui_dialog_confirm` 内 `kb_wait()` 阻塞循环**保留**（改为事件队列会破坏调用方同步语义），但绘制走令牌
3. `control.c` 新控件系统与 `gui.c` 旧控件并存，新代码优先用 `control.c`，旧代码不强制迁移

**验证**：`app.c` `screen_admin`/`screen_admin_add`/`screen_admin_edit` 中 `gui_dialog_form/gui_dialog_confirm/gui_status_bar` 调用正常，视觉与新主题一致。

## 3.3 user_verify 鉴权不破坏

**红线**：登录界面改造**不修改**鉴权判定结果、密码校验逻辑、角色权限判定。

**保障措施**：
1. `screen_login` 改造仅调整**呈现与交互方式**（图形化卡片、鼠标/触屏操作、密码输入框视觉），`user_verify(sel, pass)` 调用不变
2. 密码掩码 `*` 不变，密码缓冲 `pass[16]` 不变，`passlen` 计数不变
3. 登录成功后 `g_session = sel` 赋值不变，进入桌面 `wm_demo_run` 流程不变
4. 登录失败仍停留登录界面，`msg = "密码错误"` 提示不变（不含明文）
5. 会话重置 `wm_session_reset` 不变，切换用户/注销/锁定后清理残留窗口、重置焦点

**验证**：
- 使用正确密码登录 → 登录成功，进入桌面，会话用户正确
- 使用错误密码登录 → 登录失败，停留登录界面，与改造前判定一致
- 不同角色用户登录 → 进入桌面后角色权限与改造前一致
- 切换用户后重新登录 → 全新桌面，无上一会话残留

## 3.4 主题切换全屏生效

**保障措施**：
1. `theme_set_mode` 切换后，调用方（`sidebar_on_click`/`settings_model_set`）调用 `compositor_invalidate_all()` 标记全屏脏
2. 主循环 `wm_demo_run` 检测到全屏脏后，`compositor_compose` 全屏重绘，所有元素按新主题令牌绘制
3. 登录界面在 `screen_login` 主循环内独立检测主题切换（若登录期间主题被改变），重绘登录卡片

**验证**：切换深色/浅色主题 → 顶栏/图标/Dock/面板/窗口/登录界面同步更新。

## 3.5 显示路径降级一致

**保障措施**：
1. 令牌表分 LFB/8bpp 两套，`theme_get_color_idx` 按 `g_is_lfb` 选择
2. 毛玻璃质感：LFB 且性能允许时 `theme_get_blur_radius` 返回 8，执行 `gfx_blur_rgb`；8bpp 或性能不足时返回 0，退化为 `gfx_fill_rgb_alpha` 半透明纯色
3. 圆角/间距/字体按 `g_sf` 缩放，8bpp 与 LFB 路径下布局一致
4. 登录界面卡片尺寸由 `VGA_W/SCREEN_H` 推导，两条路径下布局一致

**验证**：分别在 8bpp 与 LFB/GOP 路径启动，布局与交互一致，差异仅限毛玻璃/抗锯齿质感降级。

## 3.6 构建流程可用

**保障措施**：
1. 本特性仅改造 `first/user/` 下 C 源码与 `first/micropython/ports/fsos/mp_entry.c`，不修改构建脚本（`first/tools/fsos.py`）
2. `CMakeLists.txt` 不新增源文件（改造均在既有文件内）
3. 既有单测保持全绿

**验证**：`python first/tools/fsos.py build` 与 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 正常工作。

---

# 四、风险与回滚策略

## 4.1 风险识别

| 风险项 | 等级 | 触发条件 | 影响 | 缓解措施 |
|:---|:---|:---|:---|:---|
| 令牌值调整导致既有界面色调突变 | 中 | `theme.c` 令牌表修改 | 既有应用界面配色变化，可能影响可读性 | 8bpp 降级表同步调整；分阶段验证（先调面板/Dock，再调控件）；保留浅色主题令牌不变作对照 |
| Dock 去重合并算法错误 | 中 | `taskbar.c` `merged[]` 构建逻辑错误 | Dock 图标缺失或重复，点击命中错乱 | `dock_app_ref` 映射表显式声明并加断言；去重合并后 `merged[]` 数量等于固定项与运行项去重并集 |
| 事件队列分发器优先级错误 | 高 | `event_queue_dispatch` 处理器注册顺序或消费逻辑错误 | 事件丢失或乱序，点击/键盘无响应或响应错乱 | 优先级枚举顺序固定；每帧 `dispatch` 后队列清空；保留 `wm_demo_run` 内联处理逻辑作回滚参考 |
| safe_callback 包装遗漏 | 中 | 主循环部分回调未替换为 `safe_callback_*` | 应用回调异常仍可能崩溃桌面 | 全量替换 `a->draw/on_key/on_mouse/on_tick/on_rmouse` 为安全包装；代码审查确认无遗漏 |
| 窗口动画几何插值错误 | 中 | `wm_window_anim_get_geom` 插值返回越界几何 | 窗口绘制越界、闪烁或残留 | 插值几何钳制至屏幕范围；动画完成时返回 `a->x/y/w/h`；动画禁用时即时切换 |
| 编译器呈现修复不彻底 | 高 | `mp_entry.c` 仍有 `vga_clear`/`fsos_repl` 全屏文本路径 | 运行 Python 仍进入全屏文本失真 | 全量搜索 `vga_clear(COL_BLACK)`/`fsos_repl` 调用点；`mp_fsos_run_buffered` 输出仅走 `console_emit`；运行验证 `.py` 程序界面保持图形化 |
| 登录界面鼠标命中与绘制不一致 | 中 | `login_measure` 与 `login_hit_test` 几何推导不同源 | 点击位置与视觉元素错位 | `login_hit_test` 使用 `login_measure` 推导的 `login_layout_t`，命中共源；可点击区域不小于令牌间距 |
| 登录界面鉴权回归 | 高 | `screen_login` 改造引入 `user_verify` 调用路径变化 | 登录判定结果与改造前不一致 | `user_verify(sel, pass)` 调用不变；密码缓冲/掩码不变；正确/错误密码登录验证回归 |
| theme.h 宏用于编译期常量上下文 | 低 | 改造中误用 `RADIUS_WINDOW`/`GRID_MD` 等于数组大小/switch-case | 编译错误 | 这些宏已委托至函数调用，仅用于运行时上下文；编译期常量需用 `enum` 或 `#define` 字面量 |
| 毛玻璃模糊性能不足 | 中 | `gfx_blur_rgb` 在低性能设备帧率下降 | 桌面帧率低于 30 FPS | `theme_get_blur_radius` 按性能档返回 0/4/8；性能不足时降级为半透明纯色；模糊仅对 Dock/面板/登录卡片，不对全屏 |

## 4.2 回滚策略

**分阶段交付**：本特性按 5 个阶段交付，每阶段可独立编译、验证、回滚。

| 阶段 | 改造内容 | 涉及差距 | 可回滚至 |
|:---|:---|:---|:---|
| 阶段 1 | 令牌对齐 + 圆角/间距收敛 + 旧控件硬编码清理 | G06/G07/G08/G18/G21 | 前序 `gui_framework` 状态 |
| 阶段 2 | Dock 去重 + 运行指示 + 控制面板精简 + Toggle 联动 + 进度条修复 | G01/G03/G04/G05/G10/G11/G12/G13 | 阶段 1 |
| 阶段 3 | 主循环接入事件队列 + safe_callback + 窗口动画 + 背景弱化 | G15/G16/G20 | 阶段 2（保留内联处理逻辑作回滚） |
| 阶段 4 | 编译器呈现修复 + 设置项联动 | G14/G17 | 阶段 3 |
| 阶段 5 | 登录界面图形化改造 | G22~G29 | 阶段 4（保留 `screen_login` 旧实现作 `screen_login_legacy` 回滚） |

**回滚方式**：
1. **阶段 1~2**：令牌值/圆角/间距调整可通过 `git revert` 回滚对应 commit
2. **阶段 3**：事件队列分发器回滚为 `wm_demo_run` 内联处理（保留旧代码注释或 `#ifdef LEGACY_EVENT_LOOP`）；safe_callback 回滚为直接调用
3. **阶段 4**：`mp_entry.c` 回滚为 `vga_clear + fsos_repl`（保留旧实现）；设置项回滚为硬编码文本
4. **阶段 5**：`screen_login` 回滚为 `screen_login_legacy`（保留旧 `draw_login_list` 实现）

**回滚验证**：每阶段回滚后运行既有单测与构建验证，确认无回归。

---

# 五、分阶段交付与验收映射

## 5.1 阶段划分

本特性按依赖关系与风险等级分 5 阶段交付，每阶段可独立编译验证。

### 阶段 1：令牌对齐与硬编码清理（低风险）

**改造文件**：`theme.c`、`theme_api.h`（新增 `theme_get_blur_radius`）、`gui.c`、`shell.c`、`sidebar.c`、`taskbar.c`、`window.c` 中硬编码圆角/色值

**改造内容**：
1. `theme.c` 深色令牌表 `dark_colors_lfb[]` 对齐概念图基准值（`COLOR_BG_PANEL=0x1e1e2e`、`COLOR_ACCENT=0x4a9eff` 等）
2. `theme.c` 圆角基础值调整（`RADIUS_PANEL_T=12`、`RADIUS_WINDOW_T=12`）
3. `theme.c` 间距基础值调整（`PADDING_MD=14`、`PADDING_PANEL=16`）
4. `taskbar.c`/`sidebar.c`/`window.c` 中硬编码圆角 22/18/26 改为 `theme_get_radius` 令牌查询
5. `gui.c` 所有硬编码 `COL_*` 替换为 `theme_get_color_idx(COLOR_*)`
6. 各模块文字绘制改用 `cjk_ui_text_ellipsis`（带省略号）

**验收映射**：spec 5.1.1（令牌对齐）、5.1.2（圆角收敛）、5.1.3（间距网格）、5.8.1（文字不截断）、G06/G07/G08/G18/G21

### 阶段 2：Dock 去重与控制面板精简（中风险）

**改造文件**：`taskbar.c`、`sidebar.c`、`shell.c`

**改造内容**：
1. `taskbar.c` 重构 `taskbar_draw` 为去重合并算法，`g_dock[]` 增加 `app_ref` 字段，构建 `merged[]` 列表
2. `taskbar.c` 运行中应用绘制底部运行指示点，焦点应用额外高亮
3. `sidebar.c` 用户卡移除时钟/日期，仅保留头像+用户名+在线绿点+展开箭头
4. `sidebar.c` `bar()` 移除最小可视宽度 `if (fw < 6) fw = 6`
5. `sidebar.c` `sidebar_init` 默认展开 `g_target=1`
6. `sidebar.c` Toggle 联动：`g_night` 与 `theme_set_mode` 同步，文案改为"深色模式"

**验收映射**：spec 5.4（Dock）、5.5（控制面板）、G01/G03/G04/G05/G10/G11/G12/G13

### 阶段 3：主循环接入与窗口动画（高风险）

**改造文件**：`wm.c`、`window.c`、`event_queue.c`、`event_queue.h`

**改造内容**：
1. `event_queue.h` 新增 `event_priority_t`/`event_handler_fn`/`event_queue_register_handler`
2. `event_queue.c` 实现 `event_queue_dispatch` 优先级分发
3. `wm.c` `wm_demo_run` 主循环改为 `event_queue_poll_from_drivers` + `event_queue_dispatch`，注册 5 优先级处理器
4. `wm.c` 所有 `a->draw/on_key/on_mouse/on_tick/on_rmouse` 替换为 `safe_callback_*`
5. `window.c`/`wm.c` 窗口开/关/最小化/还原接入 `wm_window_anim_begin`/`wm_window_anim_get_geom`
6. `window.c` `wm_draw_window` 失焦分支：标题栏明度再降 15%、阴影偏移减半

**验收映射**：spec 5.6（窗口与层叠）、5.9（设置/主题/动画联动）事件部分、G15/G16/G20

### 阶段 4：编译器呈现修复与设置联动（高风险）

**改造文件**：`mp_entry.c`、`lang.c`、`devstudio.c`、`wm.c`（`d_settings`）

**改造内容**：
1. `mp_entry.c` `mp_fsos_run` 移除 `vga_clear(COL_BLACK)` 与 `fsos_repl()` 全屏文本
2. `mp_entry.c` 新增 `mp_fsos_run_buffered`：REPL 输出走 `console_emit` 缓冲
3. `lang.c` `py_run` 中 `mp_fsos_run(MP_MODE_REPL)` 改为 `mp_fsos_run_buffered`
4. `devstudio.c` 状态栏/输出面板文字按宽度截断
5. `wm.c` `d_settings` 改为可交互控件，"深色主题"联动 `theme_set_mode`，"桌面动画"联动 `anim_set_enabled`

**验收映射**：spec 5.7（编译器修复）、5.9（设置联动）、G14/G17

### 阶段 5：登录界面图形化改造（高风险）

**改造文件**：`app.c`

**改造内容**：
1. `app.c` 新增 `login_layout_t`/`login_hit_t`/`login_measure`/`login_hit_test`/`login_draw_brand`
2. `app.c` `screen_login` 改为事件驱动（`event_queue_poll_from_drivers` + `event_queue_pop`）
3. `app.c` 卡片尺寸由分辨率推导（`card_w = clamp(VGA_W*3/8, 280, VGA_W-80)`）
4. `app.c` 密码阶段绘制输入框+聚焦环+光标
5. `app.c` 品牌标识：强调蓝徽标 + "FSOS" + "v0.2"
6. `app.c` 底部提示行与登录按钮分离排布
7. `app.c` 焦点环：选中项/密码框/登录按钮 `COLOR_BORDER_FOCUS` 描边
8. `app.c` 鼠标命中：点击用户项/登录按钮/密码框

**验收映射**：spec 5.10（登录界面）、G22~G29

## 5.2 验收检查清单

| spec 章节 | 验收条件 | 对应阶段 |
|:---|:---|:---|
| 5.1 视觉基准与设计令牌对齐 | 令牌值对齐概念图；圆角 12~16px；间距网格；毛玻璃质感；明度层级单调；无硬编码 | 阶段 1 |
| 5.2 顶部状态栏视觉对齐 | 全宽；左标识右托盘；时间 `YYYY/MM/DD HH:MM`；不截断；托盘区为面板入口 | 阶段 1+2 |
| 5.3 桌面图标视觉对齐 | 左侧垂直；尺寸一致；标签无多余空格；可读；选中/悬停反馈；双击启动 | 阶段 1 |
| 5.4 底部 Dock 视觉对齐 | 居中悬浮；图标不重复；间距 12~16px；运行指示；焦点高亮；点击行为；半透明圆角 | 阶段 1+2 |
| 5.5 右侧控制面板视觉对齐 | 滑出式；用户卡精简；系统信息；进度条一致；Toggle 联动；夜间模式自洽；收起入口 | 阶段 1+2 |
| 5.6 窗口与层叠视觉对齐 | 统一视觉；焦点突出；背景弱化；窗口动画；最大化约束；拖动缩放；无闪烁 | 阶段 1+3 |
| 5.7 编译器修复 | 运行呈现正确；输出回填；状态可感知；错误可读；不锁死；资源释放；快捷键不变 | 阶段 4 |
| 5.8 UI 美观性提升 | 文字不截断；对齐规范；间距一致；字体清晰；色彩协调；层级清晰；图标统一；低分辨率美观 | 阶段 1 |
| 5.9 设置/主题/动画联动 | 设置项真实生效；主题全屏生效；动画全局开关；动画不阻塞；事件有序分发；回调隔离 | 阶段 3+4 |
| 5.10 登录界面视觉对齐 | 统一视觉基准；卡片自适应；边界清晰；信息密度；密码反馈；底部不重叠；焦点可见；非颜色线索；品牌标识；鼠标触屏；分辨率一致；鉴权不变；掩码安全；会话重置；面板衔接；主题联动；绘制性能 | 阶段 5 |

---

# 六、设计决策汇总

| 决策项 | 选项 | 决策理由 |
|:---|:---|:---|
| 令牌对齐策略 | 修改 `theme.c` 深色令牌表为概念图基准值 | 令牌表为静态数组，修改即全局生效；8bpp 降级表同步调整；不新增令牌类别 |
| Dock 去重方案 | 运行时构建 `merged[]` 去重并集列表 | 避免修改 `g_dock[]` 静态数组结构；每帧重建开销可忽略（NDOCK+NAPP ≤ 16） |
| 登录界面改造方案 | 从 TUI 改造为现代图形化，事件驱动 | spec 5.10.1.18 禁止维持终端风格 TUI；复用 Theme 令牌与事件队列；`user_verify` 不变 |
| DevStudio Python 呈现修复方案 | 移除 `vga_clear + fsos_repl` 全屏文本，REPL 走 `console_emit` 缓冲 | spec 5.7.1.1/5.7.1.8 禁止全屏文本直写；输出经缓冲回填至图形化输出区 |
| Control System 接入策略 | `sidebar_on_click` 已接入，本特性补齐 Toggle 联动 | 控制面板已实现滑出/动画/命中，仅需补齐 `g_night` 与 `theme_set_mode` 同步 |
| event_queue 主循环接入方案 | `wm_demo_run` 改为 `poll_from_drivers + dispatch`，注册 5 优先级处理器 | 事件队列已实现采集与缓冲，仅需实现分发与替换内联处理 |
| safe_callback 主循环接入方案 | 全量替换 `a->draw/on_key/...` 为 `safe_callback_*` | 回调隔离已实现，仅需主循环替换调用 |
| 动画接入窗口操作方案 | `wm_window_anim_begin/get_geom` 插值几何 | 动画系统已支持非阻塞 tick + ease-out，仅需窗口操作调用 `anim_create` 并按 progress 插值 |
| 设置界面主题/动画开关联动方案 | `d_settings` 改为 `control_t` 可交互控件，`on_change` 调用 `theme_set_mode`/`anim_set_enabled` | 控件系统已支持 5 态 + 焦点管理，仅需设置项绑定回调 |
| 毛玻璃质感方案 | LFB 且性能允许时 `gfx_blur_rgb`，否则半透明纯色 | spec 5.1.1.4 允许降级；`theme_get_blur_radius` 按性能档返回 0/4/8 |
| 背景窗口弱化方案 | 失焦标题栏明度再降 15%、阴影偏移减半、边框改 `COLOR_BORDER` | spec 5.6.1.3 要求背景弱化；现有弱化程度不足 |
| `g_night` 语义统一方案 | 文案改为"深色模式"，`g_night` 与 `theme_get_mode()==DARK` 同步 | spec 5.5.1.9 要求夜间模式语义自洽；系统默认深色主题 |
| 登录卡片尺寸推导方案 | `card_w = clamp(VGA_W*3/8, 280, VGA_W-80)`，`card_h` 由内容推导 | spec 5.10.1.2 要求自适应、不过小；移除硬上限 250/176 |
| 事件队列高频鼠标节流方案 | `poll_from_drivers` 中连续 `EV_MOUSE_MOVE` 仅保留最新 | 避免高频鼠标移动淹没键盘事件；spec 5.9.1.5 要求节流合并 |

---

> **设计文档结束**
> 本设计文档基于 `.codeartsdoer/specs/gui_visual_align/spec.md`（1152 行）生成，覆盖 spec 5.1~5.10 全部能力模块、21 项视觉差距清单 G01~G21、登录界面 8 类差距 G22~G29。
> 设计遵循"收敛式对齐"原则：不推翻既有 `gui_framework` 架构，不重造基础设施，仅在既有模块内改造呈现与接入。
> 兼容性红线：`app_t` 回调契约不变、`user_verify` 鉴权不变、密码掩码不变、构建流程可用。
> 分 5 阶段交付，每阶段可独立编译验证与回滚。


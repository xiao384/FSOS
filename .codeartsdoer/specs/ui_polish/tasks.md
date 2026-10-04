# 图形界面 UI 优化编码任务规划（Feature: ui_polish）

> 本文档将 `spec.md` 的三大需求（圆角 UI 视觉统一 / 界面全面中文化 / 界面清晰度提升）
> 与 `design.md` 的增量技术设计方案转化为可执行、可验收的编码任务清单。
>
> 改造范围：`first/kernel/drivers/gfx.c|h`、`first/kernel/drivers/vga.c|h`、
> `first/user/theme.h`（新增）、`first/user/wm.c`、`first/user/gui.c|h`、
> `first/user/app.c`、`first/user/taskmgr.c`、`first/user/cjk.c`。

---

## 1. 基础设施：圆角绘制原语与主题声明

> 为上层界面圆角化与清晰度提升提供统一绘制能力与参数源。
> 本组任务为后续所有圆角化与主题化任务的前置依赖，必须最先完成。

### 1.1 实现图形核心圆角填充与描边原语
- [ ] 在 `first/kernel/drivers/gfx.h` 声明 `gfx_fill_round_idx(int x0, int y0, int x1, int y1, int r, uint8_t idx)` 与 `gfx_round_rect_idx(int x0, int y0, int x1, int y1, int r, uint8_t idx)` 两个接口
- [ ] 在 `first/kernel/drivers/gfx.c` 实现 `gfx_fill_round_idx`：内部先钳制 `r = min(r, min(w,h)/4)`，r=0 时退化为 `gfx_fill_idx`；r>0 时四角画 1/4 圆弧像素、四边画直线、内部填充
- [ ] 在 `first/kernel/drivers/gfx.c` 实现 `gfx_round_rect_idx`：仅描边圆角矩形，半径钳制逻辑同上，r=0 时退化为 `gfx_rect_idx`
- [ ] 确保所有像素写入经 `gfx_pixel_idx` 裁剪越界，不触发 `gfx_flip`

### 1.2 实现 VGA 前端圆角原语委托层
- [ ] 在 `first/kernel/drivers/vga.h` 声明 `vga_fill_round_rect(int x0, int y0, int x1, int y1, int r, uint8_t c)` 与 `vga_draw_round_rect(int x0, int y0, int x1, int y1, int r, uint8_t c)`
- [ ] 在 `first/kernel/drivers/vga.c` 实现二者分别委托到 `gfx_fill_round_idx` / `gfx_round_rect_idx`，保持与既有 `vga_fill_rect` / `vga_draw_rect` 并存

### 1.3 创建主题集中声明头文件
- [ ] 新建 `first/user/theme.h`，包含 `vga.h`（COL_* 依赖）
- [ ] 声明圆角半径常量：`RADIUS_WINDOW=3`、`RADIUS_PANEL=3`、`RADIUS_CTRL=2`
- [ ] 声明可读对比组合宏：`TXT_ON_PANEL`、`TXT_ON_ACCENT`、`TXT_ON_TASKBAR`、`TXT_ON_WALL`、`TXT_ON_WHITE`、`TXT_ON_TITLE`、`TXT_ON_FIELD`、`TXT_ON_HI`（每宏展开为 `fg, bg` 两个调色板索引）
- [ ] 声明字体规格常量：`FONT_CJK_W=16`、`FONT_CJK_H=16`、`FONT_ASCII_W=8`、`FONT_ASCII_H=8`、`LINE_H=18`

### 1.4 实现圆角命中判定助手
- [ ] 在 `first/user/wm.c` 新增 `static int round_rect_hit(int mx, int my, int x, int y, int w, int h, int r)`：点在矩形包围盒外返回 0；点在四角外侧空白三角区返回 0；否则返回 1
- [ ] 内部对 r 执行与绘制一致的钳制 `r = min(r, min(w,h)/4)`，保证命中与绘制几何一致

## 2. 窗口与桌面框架圆角化

> 依赖：任务组 1 完成。改造窗口管理器 `first/user/wm.c` 的桌面框架绘制与命中。

### 2.1 改造窗口外框圆角绘制
- [ ] 在 `first/user/wm.c` 的 `draw_window` 中引入 `theme.h`，依据 `a->maximized` 计算圆角半径（最大化=0，非最大化=`RADIUS_WINDOW`）
- [ ] 将窗口外框填充与描边改用 `vga_fill_round_rect` / `vga_draw_round_rect`，最大化时退化为既有直角绘制
- [ ] 标题栏与三个控制按钮（最小化/最大化/关闭）改用 `RADIUS_CTRL` 圆角，按钮可点击区域尺寸不缩小
- [ ] 引入 `theme.h` 后将标题栏文本颜色对比替换为 `TXT_ON_TITLE`

### 2.2 改造窗口命中判定排除圆角外侧空白
- [ ] 在 `first/user/wm.c` 的 `win_hit` 中，矩形包围盒命中后追加 `round_rect_hit` 判定，排除圆角外侧空白三角区
- [ ] 最大化窗口使用 r=0 命中（全矩形），非最大化使用 `RADIUS_WINDOW`
- [ ] 验证点击窗口圆角外侧空白不获得焦点、不启动拖动、不触发控制按钮

### 2.3 改造任务栏元素圆角
- [ ] 在 `first/user/wm.c` 的 `draw_taskbar` 中，开始按钮、已打开窗口按钮、时钟区域改用 `vga_fill_round_rect`（半径 `RADIUS_CTRL`）
- [ ] 任务栏整体保持直角（贴边屏幕边缘），高度与可用空间不收缩
- [ ] 按钮悬停高亮同步使用圆角，半径与普通态一致

### 2.4 改造开始菜单圆角
- [ ] 在 `first/user/wm.c` 的 `draw_start_menu` 中，面板改用 `vga_fill_round_rect`（半径 `RADIUS_PANEL`）
- [ ] 磁贴项与悬停高亮背景改用圆角（半径 `RADIUS_CTRL`），点击磁贴功能保持正常

### 2.5 改造桌面图标高亮圆角
- [ ] 在 `first/user/wm.c` 的 `draw_icons` 中，选中/悬停高亮背景块改用 `vga_fill_round_rect`（半径 `RADIUS_CTRL`）
- [ ] 双击打开应用行为不受影响，图标标签文字不被圆弧裁剪

### 2.6 改造右键菜单圆角
- [ ] 在 `first/user/wm.c` 的 `draw_context_menu` 中，面板改用 `vga_fill_round_rect`（半径 `RADIUS_PANEL`）
- [ ] 悬停项背景改用圆角（半径 `RADIUS_CTRL`），点击任意菜单项功能保持正常

## 3. 控件圆角化（按钮 / 输入框 / 对话框 / 帮助层）

> 依赖：任务组 1 完成。改造对话框框架 `first/user/gui.c` 与帮助覆盖层。

### 3.1 改造按钮圆角绘制
- [ ] 在 `first/user/gui.c` 的 `gui_button` 中，按钮填充与描边改用 `vga_fill_round_rect` / `vga_draw_round_rect`（半径 `RADIUS_CTRL`）
- [ ] 普通/悬停/焦点三态使用同一半径，仅颜色/亮度变化，引入 `theme.h` 对比组合
- [ ] 按钮文字不被圆弧裁剪，最小尺寸按钮仍保持矩形可辨识性

### 3.2 改造输入框圆角绘制
- [ ] 在 `first/user/gui.c` 的 `gui_textbox` 中，文本框背景与描边改用圆角原语（半径 `RADIUS_CTRL`）
- [ ] 光标显示与字符输入行为不受影响，输入内容不被圆弧裁剪

### 3.3 改造对话框面板圆角绘制
- [ ] 在 `first/user/gui.c` 的 `gui_dialog_form` 中，面板填充与描边改用 `vga_fill_round_rect`（半径 `RADIUS_PANEL`），标题条仍可区分
- [ ] 在 `first/user/gui.c` 的 `gui_dialog_confirm` 中同步应用圆角面板
- [ ] 引入 `theme.h`，面板文本对比使用 `TXT_ON_PANEL`，字段标签使用 `TXT_ON_FIELD`

### 3.4 改造帮助覆盖层圆角绘制
- [ ] 在 `first/user/wm.c` 的 `draw_help_overlay` 中，面板改用 `vga_fill_round_rect`（半径 `RADIUS_PANEL`）
- [ ] 热键列表可完整阅读，文本不被圆弧裁剪

## 4. 界面全面中文化

> 依赖：任务组 1.3（theme.h）完成。将面向用户的英文静态文案替换为简体中文常量，绘制改用 `cjk_text` 支持汉字。

### 4.1 登录界面中文化
- [ ] 在 `first/user/app.c` 的 `draw_login_list` 中，将英文常量（"FSOS Login"/"Select User:"/"User:"/"Role:"/"Password:"/"[ENTER] to input"/"UP/DOWN select..."）替换为中文常量
- [ ] 文案绘制由 `vga_draw_text` 改用 `cjk_text` 以支持汉字，布局微调适配汉字 16px 宽
- [ ] 用户名本身与 FSOS 等专名保留原文，快捷键字母（ENTER/UP/DOWN）保留

### 4.2 主界面中文化
- [ ] 在 `first/user/app.c` 的 `screen_main` 中，将英文文案（"WELCOME"/"Role: "/"Terminal"/"Users"/"Desktop"/"Tasks"/"Lock"）替换为中文常量
- [ ] 应用图标标签改用 `cjk_text` 绘制，欢迎语与状态消息中文化
- [ ] 快捷键提示字母（T/M/G/P/L）保留，仅说明性文案中文化

### 4.3 用户管理界面中文化
- [ ] 在 `first/user/app.c` 的 `draw_admin_list` / `screen_admin_add` / `screen_admin_edit` 中，将英文文案（"User Manager"/"Users:"/"Selected:"/"Username:"/"Password:"/"Admin(1/0):"/"Add User"/"Edit User"/"Delete User"/"OK"/"Cancel"）替换为中文常量
- [ ] `DialogField.label` 改为中文常量指针，按钮文案中文化
- [ ] 增删改提示消息中文化，确认对话框文案中文化

### 4.4 任务管理器中文化
- [ ] 在 `first/user/taskmgr.c` 中，将英文文案（"Task Manager"/"PERFORMANCE"/"CPU"/"MEM"/"Uptime"/"Procs"/"Run"/"PID NAME STATE CPU MEM"）替换为中文常量
- [ ] 分组标签（"系统必要进程"/"系统非必要进程"/"程序进程"）与性能指标标签中文化
- [ ] 列表表头与操作提示改用 `cjk_text` 绘制，PID/数值等保留 ASCII

### 4.5 状态提示中文化
- [ ] 在 `first/user/app.c` 中，将英文状态消息（"WRONG PASSWORD"/"NO PERMISSION: admin only"/"User added & saved" 等）替换为中文常量
- [ ] 登录失败、无权限、添加/删除成功/失败等提示均中文化，提示仍正常显示不丢失信息
- [ ] 确保同一概念（如"用户"）在各界面译法统一，无同义异译

## 5. 文字渲染与界面清晰度提升

> 依赖：任务组 1.3（theme.h）、任务组 4 完成。增强缺字降级、统一对比组合、验证混排与截断。

### 5.1 实现缺字占位符渲染
- [ ] 在 `first/user/cjk.c` 的 `draw_cjk` 中，`cjk_lookup` 返回 NULL 时绘制 16×16 方框占位符（fg 描边 + bg 填充）
- [ ] 占位符可见且可辨识，不影响相邻文字布局与阅读
- [ ] 验证界面文本中出现的未收录字符不再呈现空白格

### 5.2 统一文本对比组合应用
- [ ] 在 `first/user/wm.c`、`first/user/gui.c`、`first/user/app.c`、`first/user/taskmgr.c` 中，将散落的 fg/bg 直接常量替换为 `theme.h` 的 `TXT_ON_*` 对比组合宏
- [ ] 确保正文前景色与背景色不同色系，状态提示（错误/成功/提示）与背景对比可读
- [ ] 验证桌面窗口、任务栏、开始菜单、对话框、状态栏的正文均清晰可辨

### 5.3 验证中英混排对齐与长文本截断
- [ ] 验证 `cjk_text` 中英混排时 ASCII 字符在汉字格内垂直居中，无底部/顶部错位
- [ ] 验证 `cjk_text_ellipsis` 按字符安全截断并追加省略号，超长文本不溢出覆盖相邻元素
- [ ] 检查窗口标题、按钮标签、桌面图标标签、开始菜单磁贴标签的混排对齐与截断行为

## 6. 集成测试与验证

> 依赖：任务组 1-5 完成。覆盖功能回归、中文化完整性、清晰度与性能。

### 6.1 圆角化功能与命中回归测试
- [ ] 验证非最大化窗口四角呈圆角，最大化窗口四角为直角并贴齐屏幕边缘
- [ ] 验证点击窗口圆角外侧空白不命中窗口（焦点不变、不拖动、不触发按钮）
- [ ] 验证窗口控制按钮（最小化/最大化/关闭）在圆角化后可独立点击，功能正常
- [ ] 验证任务栏按钮、开始菜单磁贴、桌面图标高亮、右键菜单项均呈圆角且功能正常
- [ ] 验证最大化→还原往返后圆角样式完整恢复，无状态丢失

### 6.2 中文化完整性验证
- [ ] 遍历登录、主界面、用户管理、任务管理器、桌面，确认面向用户的静态文案均为简体中文
- [ ] 确认专有名词（FSOS、Python、C/C++、Java、root、admin、MB/GB）保留原文
- [ ] 确认无中英混杂残留拼接（如"添加 Add User"），同一概念译法统一
- [ ] 确认快捷键（T/M/G/P/L/F1/Win 系列）含义与行为不变

### 6.3 清晰度与对比度验证
- [ ] 在桌面窗口、任务栏、开始菜单、对话框逐一检查正文与背景对比清晰可辨
- [ ] 验证鼠标指针在白底任务栏与深色壁纸上均清晰可见
- [ ] 验证状态栏提示（登录失败、添加成功、无权限）与背景对比可读
- [ ] 验证低对比背景下焦点态通过亮度/边框差异可辨识

### 6.4 性能与脏帧节流回归测试
- [ ] 验证圆角化后单帧全屏合成耗时增幅不超过 20%（相对直角基线）
- [ ] 验证鼠标静止、无按键、无动态内容时不引入额外周期性重绘（dirty 节流保持）
- [ ] 验证时钟窗口按秒刷新、任务栏时钟按分钟/秒刷新节拍不变

## 7. 部署与配置

> 依赖：任务组 1-6 完成。确认配置项与双模式兼容。

### 7.1 主题参数配置确认
- [ ] 确认 `theme.h` 的 `RADIUS_WINDOW`/`RADIUS_PANEL`/`RADIUS_CTRL` 值符合 spec 6.1 约束（窗口/面板 2~4 像素，控件 ≤短边/4，最大化=0）
- [ ] 确认 `TXT_ON_*` 对比组合均来自已登记调色板索引 0..31，无未登记颜色
- [ ] 确认 `FONT_*` 与 `LINE_H` 符合 spec 6.2 约束（汉字 16×16，ASCII 8×8，行距 ≥16px）

### 7.2 双显示模式兼容验证
- [ ] 在 8bpp mode13h 模式下验证圆角、中文、清晰度视觉与行为一致
- [ ] 在线性帧缓冲（LFB）模式下验证圆角、中文、清晰度视觉与行为一致
- [ ] 验证既有调色板索引 0..20 含义未被破坏，旧界面（终端/登录/任务管理）正常显示

## 8. 审查与验证

> 依赖：任务组 1-7 完成。最终质量把关。

### 8.1 代码审查
- [ ] 审查 `gfx.c`/`vga.c` 圆角原语实现：半径钳制、越界裁剪、r=0 退化正确
- [ ] 审查 `wm.c`/`gui.c` 圆角化改造：未改变客户区回调签名、未缩小可交互面积
- [ ] 审查中文化改造：未改变交互逻辑与快捷键、密码掩码行为不变、未新增敏感信息展示
- [ ] 审查 `theme.h`：常量集中声明，无散落硬编码

### 8.2 设计一致性核对
- [ ] 核对 `design.md` 接口清单与实际实现签名一致
- [ ] 核对圆角半径选择策略（状态机）与 `draw_window` 实现一致
- [ ] 核对调色板扩展策略：未新增颜色索引，0..31 含义不变

### 8.3 变更范围确认
- [ ] 确认变更文件清单：`gfx.c|h`、`vga.c|h`、`theme.h`（新增）、`wm.c`、`gui.c|h`、`app.c`、`taskmgr.c`、`cjk.c`
- [ ] 确认未改动既有功能入口与热键（G 进桌面、F1 帮助、Win 系列快捷键）
- [ ] 确认终端与文本控制台未被纳入改造范围
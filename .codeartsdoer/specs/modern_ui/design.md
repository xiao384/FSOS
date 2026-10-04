# 界面去像素风现代化实现方案设计（Feature: modern_ui）

> 本文档将 `spec.md` 中的**平滑抗锯齿图标模板 / 柔和配色与渐变方案 / 现代窗口与任务栏样式 /
> 现代控件样式 / 间距·层级·阴影视觉规范**五大需求，转化为 FSOS 图形界面性子系统的增量技术
> 设计方案。方案建立在 `ui_polish`（圆角/中文化/清晰度）已落地基础上，明确存量改造点、
> 数据常量登记点、真彩抗锯齿 vs 8bpp 调色板降级的绘制原语方案，以及双模式一致性验证策略。

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

以下能力在 `ui_polish` 阶段已实现，本次仅在其上做增量增强，接口契约不必改动：

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 双显示路径基础适配（8bpp mode13h / VBE-LFB / GOP 原生） | gfx 核心统一索引/真彩双接口，`gfx_is_lfb()` 分支，双缓冲翻页 | `first/kernel/drivers/gfx.c:72-84,309-311,479-511`、`gfx.h:19-58` | 100% |
| 调色板 0..31 统一登记与真彩同步 | `gfx_palette[32]` + `idx_to_rgb`（LFB 下索引→真彩映射）；壁纸扩展色经 `gfx_set_palette_rgb` 写 DAC 32..159 | `gfx.c:36-70,448-454,470-478,485-492`、`vga.h:9-43` | 100% |
| 壁纸渐变位图（夜色极光 128 色带） | `aurora_wallpaper_pixels/palette`，LFB 真彩直写、8bpp 索引 32..159 | `first/user/aurora_wallpaper.h`、`wm.c:914-937`（draw_wallpaper） | 100% |
| 窗口框架圆角化 + 圆角命中判定 | `draw_window` 圆角外框/标题栏，`round_rect_hit` 排除四角外侧空白，`win_hit` 调用 | `wm.c:513-597` | 100% |
| 最大化圆角退化与阴影基础 | 1px `COL_SHADOW` 投影，仅在未最大化时绘制 | `wm.c:518-522` | 100% |
| Dock / 开始菜单 / 右键菜单圆角面板与悬停高亮 | `draw_taskbar`/`draw_start_menu`/`draw_context_menu` 均使用圆角原语与悬停色 | `wm.c:778-805,856-909,983-1000` | 100% |
| 控件圆角与键盘焦点态 | `gui_button`/`gui_textbox`/`gui_dialog_form`/`gui_dialog_confirm` 已圆角化，Tab 焦点循环可用 | `first/user/gui.c:26-48,51-157` | 100% |
| 图标双路径兼容入口（磁盘 ICN1 + 内嵌回退） | `icon_draw` / `icon_draw_builtin` / `icon_draw_auto` 签名与调用点稳定 | `first/user/icon.c:8-22,99-114`、`app.c:175` | 100% |
| 中文文案渲染 + 真彩抗锯齿字形 | `cjk_text`；`gfx_glyph_aa` / `gfx_draw_cjk_aa` 覆盖度插值实现（GOP 原生路径） | `first/user/cjk.c:88-128`、`gfx.c:372-445` | 100% |
| 脏帧节流（无变化不重绘） | 主循环 `dirty` 判定 + `gfx_flip` 翻页 | `wm.c:1206-1250` | 100% |
| GUI 对话框接口契约（表单/确认/ESC 退出/密码掩码） | `gui.h:9-31`、`gui.c`；密码仍以 `*` 掩码显示 | `gui.c:72-80` | 100% |
| 主题参数集中声明（圆角/对比组合/字体） | `theme.h`（ui_polish 1.3） | `first/user/theme.h:10-33` | 100% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 图标模板统一（外廓/圆角/内容占比/底色规则） | `wm.c draw_icon` 为 26x20 几何卡片；`icon.c` 内嵌图标为 32x32 硬边方块；磁盘图标直接索引逐像素绘 | 三套绘制各自为政：尺寸/圆角/描边/配色不统一；内容图形均为硬边 | 在 `icon.c` 内新增统一图标模板渲染（32x32 网格、统一圆角、内容占比 50~70%、柔和主色表），`wm.c draw_icon` 与磁盘图标共同委托该模板 |
| 真彩路径图标/图形抗锯齿（AA） | 仅字形有 AA（`gfx_glyph_aa`）；所有几何图元（圆/圆角矩形/直线）均为硬边 | 图标圆形/斜线在高分辨率下呈阶梯锯齿 | 新增几何 AA 原语：`gfx_line_aa` / `gfx_disc_aa` / `gfx_fill_round_rgb_aa` 等，仅作用于图元边缘 1px，控制开销 |
| 8bpp 过渡混色降级（无 AA 能力） | 8bpp 下图标边缘为纯色硬边拼接 | 无法逐像素插值；需用已登记色索引做分层过渡 | 新增 8bpp 过渡色带原语（隔行双档交替 + 预登记过渡索引映射），禁止引入临时未登记色 |
| 全局配色低饱和（柔和高饱和原色主背景） | 登录/主界面/任务管理器大面积使用 `COL_BLUE`(1) 高饱和原色为背景 | 背景色未柔化；spec 要求大面积背景均来自低饱和色组 | 新增柔和背景扩展色 `COL_UI_BG_SOFT`，app.c / taskmgr.c 背景改用；原色仅作点缀 |
| 状态提示柔和语义色（成功/错误/警告） | `app.c`/`gui.c` 使用 `COL_LGREEN`/`COL_LRED`/`COL_YELLOW` 纯原色表达状态 | 语义对但饱和度过高，属"高饱和撞色" | 新增柔和语义色 `COL_UI_SOFT_OK/ERR/WARN` 并在状态提示处替换；保持彼此可区分且可读 |
| 窗口阴影层级（聚焦/非聚焦/桌面） | 仅 1px 单层 `COL_SHADOW` 阴影，聚焦/非聚焦阴影相同 | 阴影无强弱分层，层级表达弱 | 阴影规格集中登记；聚焦窗口 2px 偏移且标题栏明度最高，非聚焦 1px 淡阴影；8bpp 用 COL_SHADOW 单层、LFB 用真彩 alpha |
| 主按钮强调 / 次要按钮区分 | `gui_dialog_form/confirm` 中确定/取消按钮同底色同样式 | 主次操作无法通过颜色区分 | `gui.c` 新增内部主按钮绘制（低饱和强调色底），对外接口签名不变 |
| 间距网格统一（2/4/8 档） | 各界面间距为散落硬编码（`+6/+8/+2` 等） | 间距随意取值，无统一基准 | `theme.h` 登记 `GRID_UNIT/SM/MD/LG` 与最小内边距，改造触及处替换 |
| 三态明度单调层级（普通<悬停<聚焦/按下） | 按钮只有聚焦/非聚焦两档；图标/Dock 高亮色由调用点自行决定 | 明度关系不集中、不单调 | 明度层级常量登记（`LUM_BG<PANEL<TITLE<FOCUS`）；控件三态绘制按层级取色 |
| Dock 图标悬停上浮 + 柔和高亮 | 悬停仅变色（`COL_ACCENT_SOFT`），图标不上浮 | 缺少"图标浮于 Dock 上方"的现代反馈 | `draw_taskbar` 悬停时图标上移 2px 并柔和高亮；命中区域不变 |
| 磁盘图标颜色越界容错 | `icon_draw` 直接 `vga_pixel` 写入 ICN1 像素，无越界索引校验 | 越界索引可致乱码色块 | 越界索引按最近登记色替换降级；保持 ICN1 文件格式不变 |
| 右键菜单/开始菜单样式统一 | 右键菜单 `COL_LGRAY` 底，开始菜单 `COL_TASKBAR` 深色底，面板风格不一致 | 两处面板观感分叉 | 统一 menu 面板样式常量（背景/描边/高亮/间距）并两处共用 |

### 1.1.3 需要新增的功能或接口

按业务模块分组：

**1) 图形核心 AA / 渐变 / 混色原语（`kernel/drivers/gfx.c` / `gfx.h`）**
- `gfx_line_aa`：Wu 直线抗锯齿（图标斜线边缘）
- `gfx_disc_aa`：抗锯齿实心圆（图标内容图形）
- `gfx_fill_round_rgb_aa` / `gfx_round_rect_rgb_aa`：真彩抗锯齿圆角矩形（窗口/面板/Dock 描边）
- `gfx_gradient_v_rgb`：真彩垂直渐变（面板/标题栏氛围过渡）
- `gfx_gradient_v_idx`：8bpp 垂直渐变（已登记色带索引分层 + 隔行双档交替）
- `gfx_trans_idx(fg,bg)`：8bpp 图标过渡色查询（预登记过渡索引表，未登记返回 0）
- `gfx_alpha_over_rgb`：真彩覆盖混合内部助手（供各 AA 原语复用）

**2) VGA 前端委托层（`kernel/drivers/vga.c` / `vga.h`）**
- `vga_gradient_v(x0,y0,x1,y1,s,e)` / `vga_alpha_over(x,y,idx,alpha)`：按显示模式委托 gfx

**3) 主题常量登记（`user/theme.h` 升级 v1.4）**
- 间距网格：`GRID_UNIT=2`、`GRID_SM=4`、`GRID_MD=8`、`GRID_LG=16`、`PAD_*`/`GAP_*`
- 阴影规格：`SHADOW_OFF`、`SHADOW_COL`、`SHADOW_FOCUS/NORM`
- 图标模板：`ICN_GRID=32`（复用 ICON_SIZE）、`ICN_RADIUS`、`ICN_CONTENT_PCT_MIN/MAX`
- 明度层级：`LUM_BG/PANEL/TITLE/FOCUS`
- 边界：以上均为编译期常量，依赖 vga.h 既有 COL_*

**4) 现代 UI 扩展色板（`kernel/drivers/vga.h` + `gfx.c` 同步）**
- `COL_UI_BASE 160` 起新增：`COL_UI_SOFT_OK` / `COL_UI_SOFT_ERR` / `COL_UI_SOFT_WARN` / `COL_UI_BG_SOFT` / `COL_UI_TITLE_SOFT` / `COL_UI_DOCK_HI_SOFT`
- `gfx.c` 新增 `gfx_palette_ext[]` 真彩表，`idx_to_rgb` 扩展查找；8bpp 下与壁纸同机制写 DAC
- 保留索引 0..31 旧含义不动

**5) 图标模板渲染（`user/icon.c` 内部重构）**
- 统一模板：32x32 网格 + `ICN_RADIUS` 外框 + 内容区居中（占比 50~70%）+ 柔和主色表 + 过渡色带
- LFB 路径：`gfx_disc_aa`/`gfx_line_aa` 绘制内容图形；8bpp 路径：过渡色带 + 索引填充
- 磁盘图标越界索引降级；`icon_draw_auto`/`icon_draw_builtin`/`icon_draw` 入口签名保持不变

**6) 窗口/任务栏/面板样式增强（`user/wm.c` 内部）**
- `draw_window` 阴影分层（聚焦/非聚焦按 `SHADOW_*`）、描边统一 1~2px、标题栏柔色
- `draw_taskbar` Dock 柔和底色 + 图标悬停上浮
- `draw_start_menu` / `draw_context_menu` 统一面板样式与网格间距
- `draw_icons` 高亮背景柔化；图标委托 icon 模板

## 1.2 存量功能详细分析

### 1.2.1 图形核心双模式与调色板（`gfx.c:36-70,470-492`）

- **接口契约**：索引接口（`gfx_*_idx`）在 LFB 下经 `idx_to_rgb` → `gfx_palette[idx]` 映射真彩；mode13h 下直接写索引字节。`gfx_set_palette_rgb(idx,r,g,b)` 仅 8bpp 下写 DAC，`idx≥32` 无副作用（LFB 忽略）。
- **业务规则**：`gfx_palette` 仅 32 项（`GFX_COLORS=32`）；索引 `≥32` 在 LFB 下 `idx_to_rgb` 返回黑（第 471 行 `(idx < GFX_COLORS) ? gfx_palette[idx] : 0`）。
- **约束（关键）**：
  - 8bpp DAC 32..159（128 项）已被壁纸占用，UI 新增色只能从 **160 起** 分配，剩余 96 项足够。
  - 新增 UI 扩展色必须**同时**同步 vga.h（索引声明）、gfx.c（真彩表 + `idx_to_rgb` 查找扩展）、DAC 编程（8bpp 初始化），否则 LFB 下会渲染成黑色、8bpp 下会渲染成旧色或乱码。
  - 既有 0..20（旧界面）与 21..31（Aurora 主题）语义不得改动。

### 1.2.2 窗口绘制 `draw_window`（`wm.c:513-564`）

- **接口契约**：入参 `app_t* a, int focused`；副作用：写后台缓冲。`win_btn_x` 计算 macOS 风格左上三控制点。
- **业务规则**：未最大化画 1px 阴影（右下 2 线 `COL_SHADOW`）；客户区圆角白底 + 描边；标题栏 18px 高；`a->draw` 回调绘制客户区。
- **扩展点**：阴影参数、描边色、标题栏底色均可替换为 `SHADOW_*`/`COL_UI_TITLE_SOFT`，不影响 `a->draw` 回调签名。
- **约束**：`TITLE_H=18`（容纳 16px 汉字）不得改变；最大化时不得绘制阴影；阴影不得参与命中（现有 `round_rect_hit` 已实现几何一致）。

### 1.2.3 图标绘制（`wm.c:260-364` draw_icon + `icon.c:8-114`）

- **接口契约**：`draw_icon(kind,x,y)` 26x20 画布；`icon_draw_auto(name,id,x,y)` 磁盘优先、内嵌回退，入口被 `app.c:175` 与开始菜单/桌面共用。
- **业务规则**：wm 内几何图标按 kind 选底色（含 `COL_LRED`/`COL_YELLOW`/`COL_LGREEN`/`COL_ORANGE`/`COL_BROWN` 等原色），内容用 `fcircle/fring/fill` 硬边绘制；icon.c 内嵌图标用 `vga_fill_rect/vga_draw_rect/icon_disc/icon_ring` 硬边绘制。
- **约束**：ICN1 磁盘格式（magic+wh+h+像素）不可改；越界索引当前无降级逻辑（`icon_draw` 直接逐像素写入）；图标命中区域由调用方矩形包围盒决定（`icon_hit` 见 `wm.c:843-851`），模板改造不得收缩命中区域。

### 1.2.4 任务栏 / Dock（`wm.c:856-909` draw_taskbar）

- **接口契约**：入参鼠标坐标；`TASKBAR_Y = SCREEN_H - TASKBAR_H(20)`。
- **业务规则**：悬浮 Dock 圆角 `COL_TASKBAR` 底；开始按钮九点网格；已开窗口按钮按窗口名宽；时钟区右下角。
- **约束**：`TASKBAR_H=20` 规格不可变；窗口按钮不覆盖时钟区（`bx>250` 截断）；命中区域不可缩小。

### 1.2.5 控件与对话框框架（`gui.c:26-157`）

- **接口契约**：`gui_button(x,y,w,text,focused)`、`gui_textbox(...)`、`gui_dialog_form/confirm(...)`，调用方为 app.c / taskmgr.c / installer.c。
- **业务规则**：按钮聚焦时 `COL_PANEL_HI`，普通 `COL_PANEL`；输入框聚焦白描边 + 白光标块；对话框 Tab/方向键循环焦点、Enter 确认、ESC 取消；密码掩码 `*`。
- **约束**：对外签名必须保持（spec 4.2.4）；主按钮强调只能通过新增内部原语实现；按钮三态需保持"普通<聚焦"明度单调，现有已满足聚焦>普通，需扩展悬停/按下档位。

### 1.2.6 应用界面与状态提示（`app.c` / `taskmgr.c`）

- **业务规则**：登录/主界面/用户管理以 `COL_BLUE` 为背景、`COL_PANEL` 为卡片；状态提示用 `COL_LGREEN/COL_LRED/COL_YELLOW`；taskmgr 背景 `COL_BLUE`、选中行 `COL_PANEL_HI`、进度条 `COL_LGREEN/COL_LCYAN`。
- **约束**：专有名词、热键、布局规格不改；提示文案已中文化，仅换色。

### 1.2.7 脏帧节流（`wm.c:1206-1250`）

- **接口契约**：`dirty` 由鼠标变化/按键/提示/应用 tick/右键菜单/强制重绘/RTC 变化驱动；`dirty=0` 整帧跳过，`gfx_flip` 不调用。
- **约束**：悬停高亮、Dock 上浮等状态变更必须复用既有 `dirty` 通道（鼠标移动已置位）；样式改造不得引入额外周期性重绘；AA/渐变绘制仅发生在已有脏帧路径内，不改变节流节拍（时钟按分钟、时钟窗口按秒不变）。
---

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

```plantuml
@startuml
!define RECTANGLE class
left to right direction

actor "用户" as U
rectangle "图形界面子系统（去像素风现代化）" as UI #lightblue {
    rectangle "主题/规格层 (theme.h v1.4)" as TH
    rectangle "现代色板 (vga.h + gfx_palette_ext)" as PL
    rectangle "绘制原语层 (gfx/vga: AA·渐变·混色)" as PR
    rectangle "渲染层 (wm/gui/app/taskmgr/icon)" as RD
}
entity "显示适配器 (8bpp / LFB/GOP)" as DISP
entity "PS/2 键盘" as KB
entity "PS/2 鼠标" as MS
entity "CMOS RTC" as RTC

U --> RD : 鼠标悬停/点击（感知现代视觉反馈）
U --> RD : 键盘操作（焦点环）
RD --> TH : 读间距/阴影/图标模板/明度层级
RD --> PL : 读柔和语义色/低饱和背景色
RD --> PR : AA/渐变/混色绘制请求
RD --> DISP : 提交合成帧（按 gfx_is_lfb() 选择能力）
RD --> KB : 按键
RD --> MS : 指针
RD --> RTC : 时间
PR --> PL : 查调色板真彩值
@enduml
```

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
package "图形核心 (kernel/drivers)" {
    [gfx.c] : palette_ext\n idx_to_rgb 扩展\n gfx_line_aa / gfx_disc_aa\n gfx_fill_round_rgb_aa\n gfx_gradient_v_rgb / _idx\n gfx_trans_idx
    [vga.c] : vga_gradient_v\n vga_alpha_over\n 委托 gfx
    [vga.h] : COL_UI_* (160+)
    [gfx.c] --> [gfx.c] : idx_to_rgb\n gfx_set_palette_rgb
}
package "界面层 (user)" {
    [theme.h] : GRID_* / SHADOW_*\n ICN_* / LUM_*
    [icon.c] : 图标模板渲染\n AA/混色分派\n 越界索引降级
    [wm.c] : draw_window(阴影分层)\n draw_taskbar(上浮/柔色)\n draw_start_menu / draw_context_menu\n draw_icons / draw_icon(模板)
    [gui.c] : 按钮主/次区分\n 三态明度层级\n 网格间距
    [app.c] : 柔和背景\n 柔和状态语义色
    [taskmgr.c] : 柔和背景/进度条
}
[theme.h] <-- [wm.c] : 常量
[theme.h] <-- [gui.c] : 常量
[theme.h] <-- [icon.c] : ICN_*
[icon.c] --> [gfx.c] : AA/混色原语
[wm.c] --> [gfx.c] : 阴影/渐变/圆角AA
[gui.c] --> [gfx.c] : 渐变/圆角
[app.c] --> [gfx.c] : 背景柔化
[wm.c] --> [icon.c] : 模板图标
@enduml
```

### 2.1.3 实现设计文档

**绘制能力模式选择（状态机）**：所有现代化绘制原语在统一入口依据 `gfx_is_lfb()` 分派：

```plantuml
@startuml
state "绘制请求" as S
state "真彩路径 (LFB/GOP)" as LFB {
    state "AA 图元: 边缘覆盖度混合" as AA
    state "渐变: 逐行 8bit 插值" as GR
}
state "8bpp 路径 (mode13h)" as M13 {
    state "图元: 已登记索引填充" as IDX
    state "渐变: 色带分层+隔行双档交替" as BAND
    state "图标过渡: gfx_trans_idx 查表" as TRANS
}

S --> LFB : gfx_is_lfb()==1
S --> M13 : gfx_is_lfb()==0
@enduml
```

**图标模板绘制流程（活动图）**：icon.c 内部统一绘制路径

```plantuml
@startuml
start
:输入 (模板id, x, y, 显示模式);
:查图标模板表 (主色索引/内容图形指令);
:画外框 32x32 圆角 (ICN_RADIUS, 主色);
if (磁盘 ICN1 且像素含越界索引) then (是)
    :按最近登记色替换索引;
endif
if (LFB) then (是)
    :AA 绘制内容图形 (gfx_disc_aa/gfx_line_aa);
    :外框描边 AA (gfx_round_rect_rgb_aa);
else (否 8bpp)
    :内容-底色间画 1 级过渡色带 (gfx_trans_idx);
    :索引填充内容图形;
endif
:写入后台缓冲 (参与脏帧节流);
stop
@enduml
```

**窗口阴影分层（决策流程）**：draw_window 内按聚焦与最大化选择阴影档位

```plantuml
@startuml
start
if (maximized) then (是)
    :阴影关闭 (直角贴边);
    stop
else (否)
    if (focused) then (是)
        :SHADOW_FOCUS: 2px 偏移强阴影\n标题栏 COL_UI_TITLE_SOFT 最亮;
    else (否)
        :SHADOW_NORM: 1px 偏移弱阴影\n标题栏明度次之;
    endif
    :阴影仅渲染, 不参与命中 (win_hit 不变);
endif
stop
@enduml
```

**渐变绘制（8bpp 分层 vs LFB 插值）**

- **LFB**：`gfx_gradient_v_rgb` 对区域逐行做 8bit 线性插值（首/末行颜色由调用方给出，每行计算一次颜色），过渡连续、无带。
- **8bpp**：`gfx_gradient_v_idx` 将色带区间 `[s..e]` 均分到行区，每行区以相邻两级索引**隔行交替**填充（第偶数行用 a、奇数行用 a+1），以"行间抖动"消除单色硬带，符合 spec 5.2.1.4"扫描行内不超相邻两级"约束；不引入任何临时未登记色。
- 适用范围：Dock/开始菜单面板氛围渐变、标题栏过渡、壁纸沿用位图不变。渐变区域为小面积矩形，逐行计算成本极低，不触碰全屏逐像素。

**性能控制策略**

- 所有 AA 计算锁定在**图元边缘 1px**（直线 bounding box、圆缘 r+1 环、圆角四角 r×r 区），主体矩形始终走 `gfx_fill_rgb`（普通填充）。
- 8bpp 路径无任何逐像素浮点/插值：渐变仅整行级切换，过渡色从静态查表获得。
- 全部绘制发生在既有 dirty 帧路径内，悬停/Dock 上浮等仅复用鼠标移动触发，无新增周期重绘。
- 性能验收：以 ui_polish 基线实测单帧全屏合成耗时，增幅 ≤20%。

## 2.2 接口设计

### 2.2.1 总体设计

| 接口分类 | 接口名 | 所在文件 | 稳定性 |
|---------|--------|---------|--------|
| 真彩 AA 原语 | gfx_line_aa / gfx_disc_aa / gfx_fill_round_rgb_aa / gfx_round_rect_rgb_aa | kernel/drivers/gfx.h | 稳定 |
| 渐变原语 | gfx_gradient_v_rgb / gfx_gradient_v_idx | kernel/drivers/gfx.h | 稳定 |
| 8bpp 过渡色助手 | gfx_trans_idx | kernel/drivers/gfx.h | 稳定 |
| VGA 委托层 | vga_gradient_v / vga_alpha_over | kernel/drivers/vga.h | 实验 |
| 现代 UI 色板 | COL_UI_*（160 起，6 项） | kernel/drivers/vga.h + gfx.c | 稳定 |
| 主题规格常量 | GRID_* / SHADOW_* / ICN_* / LUM_* / PAD_* / GAP_* | user/theme.h | 稳定 |
| 图标模板 | icon.c 内部重构（签名不变） | user/icon.c | 稳定 |
| 窗口/任务栏/菜单样式 | draw_window / draw_taskbar / …（内部函数） | user/wm.c | 稳定 |
| 控件增强 | gui.c 内部主按钮原语 | user/gui.c | 实验 |

**接口变更策略**：全部为**新增接口或内部函数改造**，存量对外接口（`icon_draw_auto`、`gui_dialog_form`、`gui_button`、`wm_launch_app`、`a->draw` 回调、COL_ 0..31）签名与语义保持零改动；仅新增 `COL_UI_*` 扩展 vga.h 色板。8bpp 与 LFB 的分支集中在 gfx 原语内部与 `icon.c` 的模板分派处（spec 4.4.3 统一分支位置）。

### 2.2.2 接口清单

#### 2.2.2.1 真彩抗锯齿原语（gfx.h）

**接口签名**
```c
// 抗锯齿直线 (Wu): 只写线段包围盒内边缘像素, 内部按显示模式/缩放处理
void gfx_line_aa(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b);
// 抗锯齿实心圆: 边缘 1px 做 fg 相对当前后台缓冲的覆盖度混合
void gfx_disc_aa(int cx, int cy, int rr, uint8_t r, uint8_t g, uint8_t b);
// 抗锯齿圆角矩形 (填充/描边): 四角按距离场插值, 主体矩形走 gfx_fill_rgb
void gfx_fill_round_rgb_aa(int x0, int y0, int x1, int y1, int rad,
                           uint8_t r, uint8_t g, uint8_t b);
void gfx_round_rect_rgb_aa(int x0, int y0, int x1, int y1, int rad,
                           uint8_t r, uint8_t g, uint8_t b);
```

**业务说明**：为图标内容（圆形、斜线）与窗口/面板描边提供平滑边缘；`rad=0` 退化为直角填充/描边。

**前置条件**：gfx_init 完成；背景缓冲已含目标背景色（必要时先 `gfx_fill_rgb`）。

**后置条件**：后台缓冲目标图元像素写入；不触发 `gfx_flip`；8bpp 路径下接口内部退化为索引原语（保证行为不崩）。

**异常映射**：半径自动钳制 `min(w,h)/4`；越界像素由出口裁减丢弃。

**调用示例**
```c
gfx_disc_aa(cx, cy, 6, 0x3F, 0xB0, 0xFF);               // 图标圆形内容 (LFB)
gfx_fill_round_rgb_aa(x, y, x+31, y+31, RADIUS_PANEL, 45, 60, 90);   // 图标外框
```

#### 2.2.2.2 渐变原语（gfx.h）

**接口签名**
```c
// 真彩垂直渐变: 顶 (r1,g1,b1) -> 底 (r2,g2,b2), 逐行 8bit 插值
void gfx_gradient_v_rgb(int x0, int y0, int x1, int y1,
                        uint8_t r1, uint8_t g1, uint8_t b1,
                        uint8_t r2, uint8_t g2, uint8_t b2);
// 8bpp 垂直渐变: 色带 [s..e] (均含) 已登记索引分层 + 隔行双档交替
void gfx_gradient_v_idx(int x0, int y0, int x1, int y1, uint8_t s, uint8_t e);
// 8bpp 图标过渡色: 返回 fg 相对 bg 的 1 级过渡索引; 未登记返回 COL_BG 自身 (退化无过渡)
uint8_t gfx_trans_idx(uint8_t fg, uint8_t bg);
```

**业务说明**：面板/Dock 氛围渐变与图标边缘过渡；8bpp 实现满足"扫描行内颜色差不超过相邻两级"。

**前置条件**：传入色索引均已登记（`gfx_trans_idx` 查静态表）。

**后置条件**：后台缓冲渐变区域写入；不触发 `gfx_flip`。

**异常映射**：`s>e` 时交换；区域小于档数时退化单色填充；越界索引按最近登记色。

**调用示例**
```c
gfx_gradient_v_idx(x0, y0, x1, y1, COL_WALL_A, COL_WALL_C);          // 8bpp 面板氛围
gfx_gradient_v_rgb(x0, y0, x1, y1, 60, 72, 100, 24, 30, 48);         // LFB 标题栏过渡
```

#### 2.2.2.3 现代 UI 扩展色板（vga.h 声明 + gfx.c 同步）

**接口签名**
```c
// vga.h: 现代 UI 扩展色 (索引 160+, 保留 0..31; 8bpp DAC 32..159 为壁纸)
#define COL_UI_BASE        160
#define COL_UI_SOFT_OK     160   // 低饱和柔和绿 (成功)
#define COL_UI_SOFT_ERR    161   // 低饱和柔和红 (错误)
#define COL_UI_SOFT_WARN   162   // 低饱和柔和琥珀 (警告)
#define COL_UI_BG_SOFT     163   // 登录/主界面低饱和夜色蓝灰背景
#define COL_UI_TITLE_SOFT  164   // 现代标题栏柔和深蓝
#define COL_UI_DOCK_HI_SOFT 165  // Dock/菜单悬停柔和浅蓝

// gfx.c: 新增扩展真彩表 (6-bit DAC 值, 与 gfx_palette 同格式)
//   extern const uint32_t gfx_palette_ext[GFX_COLORS_EXT];
//   idx_to_rgb(): idx<32 查 gfx_palette; 32<=idx<32+EXT 查 gfx_palette_ext(offset 160)
```

**业务说明**：在保留旧索引含义基础上扩展柔和语义色与背景色；8bpp 与 LFB 两侧色彩语义一致。

**前置条件**：`COL_UI_*` 三处同步（vga.h 索引 / gfx.c 真彩表+查找 / DAC 编程注入，注入点复用 `gfx_set_palette_rgb`，由 `wm_demo_run` 初始化段与壁纸色一并写入）。

**后置条件**：LFB 下 `gfx_fill_idx(COL_UI_SOFT_OK)` 渲染为柔和绿；8bpp 下 DAC 同步。

**调用示例**
```c
vga_fill_rect(0, 0, VGA_W-1, SCREEN_H-1, COL_UI_BG_SOFT);   // 登录界面柔和背景
gui_status_bar("已添加并保存", COL_UI_SOFT_OK);             // 柔和成功语义色
```

**与存量兼容约束**：0..31 全部保持旧值；壁纸 32..159 保持占用；`GFX_COLORS=32` 常量不缩小、语义不解释为"上限"（新增 EXT 查找在 `idx_to_rgb` 内并列处理）。

#### 2.2.2.4 主题规格常量（theme.h）

**接口签名**
```c
// ---- 间距网格 (spec 6.3.1: 基数 2px, 常用档 2/4/8/16) ----
#define GRID_UNIT  2
#define GRID_SM    4     // 控件内边距/细间距
#define GRID_MD    8     // 元素间距/面板内边距
#define GRID_LG   16     // 分组/区块间距
#define PAD_CTRL   (GRID_SM)   // 按钮文字、输入框内容与边框最小间距
#define PAD_PANEL  (GRID_MD)   // 面板内容最小内边距
#define GAP_CTRL   (GRID_MD)   // 控件间间距 (spec 5.4.1.6 正整数倍)
#define GAP_SECTION (GRID_LG)  // 分组间距

// ---- 阴影规格 (spec 6.3.3: 窗口阴影 > 面板阴影 > 控件无投影) ----
#define SHADOW_OFF   2         // 统一偏移 (像素)
#define SHADOW_COL   COL_SHADOW
#define SHADOW_FOCUS 1         // 聚焦窗口: 2px 强档
#define SHADOW_NORM  0         // 非聚焦窗口: 1px 弱档
// 窗口可用 SHADOW_FOCUS/NORM, 对话框默认 SHADOW_NORM, 按钮不投影

// ---- 图标模板 (spec 6.1.1/6.1.2/6.1.3) ----
#define ICN_GRID      ICON_SIZE        // 32 (来自 icon.h)
#define ICN_RADIUS    (RADIUS_PANEL)   // 外廓圆角 4px
#define ICN_CONTENT_PCT_MIN  50        // 内容区占比下限
#define ICN_CONTENT_PCT_MAX  70        // 内容区占比上限

// ---- 明度层级 (spec 6.2.5: 壁纸<面板<标题栏/聚焦) ----
#define LUM_BG      0
#define LUM_PANEL   1
#define LUM_TITLE   2
#define LUM_FOCUS   3
// 控件三态明度: 普通<悬停<聚焦/按下, 由各绘制点按档位取色 (单调不越级)
```

**业务说明**：将间距、阴影、图标模板、明度层级全部收口到主题声明处，杜绝散落硬编码（spec 4.4.1 / 5.5.1.6）。

**前置条件**：包含 vga.h（依赖 COL_SHADOW/ICON_SIZE 之前先包含 icon.h 或 vga.h）。

**后置条件**：无（编译期常量）。

**调用示例**
```c
cjk_text(x + PAD_CTRL, y, label, fg, bg);        // 按钮文字内边距
fill(x + a->x + SHADOW_OFF, ...);                // 窗口阴影按档位偏移
```

#### 2.2.2.5 图标模板渲染（icon.c 内部重构）

**接口签名**：对外 `int icon_draw(const char*,int,int)` / `int icon_draw_builtin(int,int,int)` / `int icon_draw_auto(const char*,int,int,int)` 全部保持；内部新增
```c
// 模板化绘制: 外框圆角 32x32 + 内容图形 + 过渡带/AA, 双模式分派在此集中
static void icon_render(int kind, int x, int y);
// 磁盘像素越界索引降级: 越界 -> 最近登记色
static uint8_t icon_sanitize(uint8_t idx);
```

**业务说明**：桌面图标、开始菜单磁贴图标、icon.c 内嵌图标共用同一模板（外廓/圆角/底色/内容占比），结束风格孤岛；8bpp 下内容-底色加 1 级过渡带，LFB 下 AA 平滑。

**前置条件**：gfx 已初始化。

**后置条件**：图标按模板写入后台缓冲；`icon_draw_auto` 的磁盘优先/内嵌回退语义不变。

**异常映射**：磁盘图标文件缺失/损坏 → 原样回退内嵌（既有逻辑）；越界索引 → `icon_sanitize` 降级；内容图形越界 → 不绘制该像素（不裁剪既有内容区）。

**调用示例**：无外部变更，调用点保持 `icon_draw_auto(name, id, ix, iy)`。

#### 2.2.2.6 窗口 / 任务栏 / 菜单样式增强（wm.c 内部函数）

**接口签名**：对既有 draw 函数就地增强，无新增对外接口。
```c
static void draw_window(app_t*, int focused);   // 阴影分层 + 标题栏柔色 + 统一描边
static void draw_taskbar(int mx, int my);       // Dock 柔色 + 图标悬停上浮 2px
static void draw_start_menu(int mx, int my);    // 统一面板/磁贴模板 + GRID 间距
static void draw_context_menu(int mx, int my);  // 与开始菜单同套面板样式
static void draw_icons(int mx, int my);         // 高亮柔化 + 委托图标模板
```

**业务说明**：聚焦窗口 `SHADOW_FOCUS`（2px 强阴影）且标题栏 `COL_UI_TITLE_SOFT`；非聚焦 `SHADOW_NORM`（1px 弱阴影）；Dock 悬停图标 `iy-2` 上浮且高亮 `COL_UI_DOCK_HI_SOFT`；两处菜单共用面板常量。

**前置条件**：theme.h 常量与 COL_UI_* 已登记。

**后置条件**：视觉状态随鼠标/聚焦切换，全部经既有 dirty 通道触发。

**异常映射**：最大化不画阴影（还原恢复）；Dock 高度/`TASKBAR_H`/`TITLE_H` 规格不变量不受影响；阴影不参与命中。

#### 2.2.2.7 控件增强（gui.c）

**接口签名**：对外签名不变；新增内部
```c
// 主按钮: 低饱和强调色底 (智能区分于次要按钮), 三态明度单调
static void gui_button_primary(int x, int y, int w, const char* text, int state);
// state: 0=普通 1=悬停/聚焦 2=按下 (明度单调递增)
```
对话框内由 `gui_dialog_form`/`gui_dialog_confirm` 对确认按钮调用主按钮原语。

**业务说明**：主按钮（确定/是）使用低饱和强调色、次要按钮（取消/否）使用中性面板色，文字对比仍满足 TXT_ON_* 组合；按钮/面板同色系时以描边区分可点性。

**前置条件**：无。

**后置条件**：对话框视觉更新；键盘导航/ESC 退出/密码掩码行为不变。
## 2.3 数据模型

### 2.3.1 设计目标

1. 视觉参数（间距网格、阴影规格、图标模板、明度层级、柔和色）全部集中登记，与既有 `theme.h`/`vga.h`/`gfx_palette` 兼容共存。
2. 新增 8bpp 扩展色索引位于壁纸占用区（32..159）之后，保证 0..31 旧语义与壁纸 128 色不被破坏。
3. 图标模板作为单一数据源同时驱动桌面图标/开始菜单磁贴/内嵌图标三处绘制，消除风格孤岛。
4. 双模式视觉一致性靠"一份参数表 + 绘制原语按模式分派"实现：参数恒一致，能力差异由原语层消化。

### 2.3.2 模型实现

```plantuml
@startuml
class "主题规格 (theme.h)" as Theme {
    GRID_UNIT/SM/MD/LG, PAD_*, GAP_*
    SHADOW_OFF/COL/FOCUS/NORM
    ICN_GRID/ICN_RADIUS/ICN_CONTENT_PCT_*
    LUM_BG/PANEL/TITLE/FOCUS
}
class "现代扩展色板 (vga.h + gfx.c)" as Palette {
    COL_UI_SOFT_OK/ERR/WARN
    COL_UI_BG_SOFT / TITLE_SOFT / DOCK_HI_SOFT
    gfx_palette_ext[6] : uint32_t
    idx_to_rgb 扩展查找
}
class "图标模板 (icon.c 内部)" as IconTpl {
    - kind : int
    - 主色索引 : uint8_t     ``来自柔和色组
    - 内容图形指令集合
    - 过渡色映射 : (fg,bg)->idx ``gfx_trans_idx
    + render(lfb) : void     ``AA / 混色分派
}
class "阴影档位 (wm 内部)" as Shadow {
    + offset : int           ``SHADOW_OFF/2
    + strong : int           ``聚焦=强, 非聚焦=弱
    + title_idx : uint8_t    ``COL_UI_TITLE_SOFT / COL_PANEL
}
class "控件三态 (gui 内部)" as TriState {
    + state : 0|1|2          ``普通/悬停聚焦/按下
    + brightness 单调 : 低->中->高
}

IconTpl --> Palette : 主色/过渡色来自
IconTpl --> Theme : ICN_* 规格
Shadow --> Theme : 层级常量
Shadow --> Palette : 标题栏柔色
TriState --> Theme : LUM_* 档位
TriState --> Palette : 主按钮强调色
@enduml
```

**对象创建与销毁策略**
- 主题规格、色板表、图标模板表：均为编译期常量/静态表，无运行时对象与释放。
- 阴影档位、控件三态：为绘制函数内瞬时取值，无持久状态。
- 磁盘图标缓冲沿用 `icon.c` 既有 `static char buf[FS_MAX_SIZE]`，不新增缓冲。

**持久化策略**
- 本特性无新增磁盘持久化数据；所有参数为常量/静态表，随内核镜像编译。
- ICN1 磁盘图标文件格式不改（magic+尺寸+像素），仅在读取时做越界索引降级。

**与存量数据兼容策略**
- 调色板 0..31 逐一保留原值；壁纸 32..159 保持占用；扩展色仅从 160 起新增，`GFX_COLORS` 不缩小。
- `app_t`、`DialogField`、`icon.h` 对外结构零改动；新增常量全部以 `#define` 追加登记。
- `TITLE_H=18`、`TASKBAR_H=20`、`ICON_SIZE=32` 等既有规格不变量不动。
- 所有绘制点改动仅在"颜色常量引用、圆角/阴影/间距参数来源"层面，不改变任何事件处理、命中判定与键盘语义。
## 2.4 验证策略

### 2.4.1 双模式验证环境

| 模式 | 运行环境 | 路径触发 | 验证重点 |
|------|---------|---------|---------|
| 真彩 LFB | VMware（现有 `output/FSOS_UEFI.vmx` / `run-vmware.ps1`） | VBE 探测成功进入 LFB 32bpp | AA 平滑、真渐变、阴影强弱、Dock 上浮、主按钮强调 |
| 8bpp mode13h | QEMU 强制 mode13h（`run-qemu.ps1` 对应开关或临时 `gfx_init_mode13` 桩） | 无 VBE/GOP 信息回退 mode13h | 过渡混色带、色带渐变无断层、图标可辨识、无高开销路径 |
| 构建校验 | `first/build-mingw.ps1` / CMake | 全量编译 | 无新增告警、链接通过（`gfx_palette_ext`/`COL_UI_*` 三处同步完整） |

### 2.4.2 双模式一致性核验清单（对应 spec 各验收条件）

| # | 核验项 | 真彩预期 (LFB) | 8bpp 降级预期 (mode13h) | 对应 spec |
|---|--------|---------------|------------------------|-----------|
| 1 | 图标外廓/圆角统一 | 桌面与开始菜单全部图标同一模板 32x32、圆角一致 | 同左（模板与模式无关） | 5.1.1.a |
| 2 | 图标边缘平滑 | 圆形/斜线 AA 平滑无阶梯 | 内容-底色间 ≥1 级过渡色带，观感柔于改造前 | 5.1.a / 5.1.b |
| 3 | 图标主色柔和 | 全部主色来自登记柔和色组，无高饱和撞色 | 同左 | 5.1.4.a |
| 4 | 底色渐变连续 | 渐变区域连单无硬断层 | 色带分层 + 隔行交替，无单色硬带 | 5.2.1.a / 5.2.3 |
| 5 | Dock/菜单悬停高亮 | 柔和浅色（可玻璃感） | `COL_UI_DOCK_HI_SOFT` 等同索引色 | 5.2.3.a |
| 6 | 窗口聚焦层级 | 聚焦 2px 强阴影 + 标题栏最亮；切换即时跟随 | 聚焦阴影档位同样可辨（COL_SHADOW 基础上偏移/明度） | 5.3.1.a |
| 7 | 按钮三态 | 普通<悬停<按下 明度单调清晰 | 同左（纯索引色阶） | 5.4.1.a |
| 8 | 主/次按钮区分 | 确认低饱和强调色、取消中性色、均可读 | 同左 | 5.4.2.a |
| 9 | 间距成网格整数倍 | 对话框/磁贴/Dock 元素间距 = GRID 档整数倍 | 同左 | 5.5.1.a / 6.3.1 |
| 10 | 阴影层级递减 | 窗口影>面板影>控件无影 | 同左 | 5.5.1.3.a |

### 2.4.3 性能与节流验证

- **单帧合成本增幅 ≤20%**：在 `wm.c` 绘制分支（`wm.c:1232-1249`）首尾以 `get_ticks()` 计时，对 ui_polish 基线（改造前 commit）与改造后分别取满帧桌面场景多次均值比对；若超限，优先回退方案：AA 只保留图标/圆角边缘（面积不变）、渐变区域缩减行插值精读、8bpp 涨幅来源定位到具体原语。
- **脏帧节流保持**：鼠标静止、无按键、无动态内容时连续 2 秒统计 `gfx_flip` 调用次数（可在 `gfx_flip` 内临时计数器打印 COM1）；须与基线一致（首帧后为 0），确认悬停/上浮未引入空闲刷新；时钟刷新节拍（分钟级/时钟窗口秒级）不变。
- **8bpp 无高开销计算**：审查 8bpp 路径（`gfx_gradient_v_idx`/`gfx_trans_idx`）代码无逐像素浮点/插值；渐变仅整行档位切换、过渡色查静态表。

### 2.4.4 回归与安全验证

- **交互回归**：窗口拖动/最大化/还原/最小化/关闭、Tab 焦点环、Enter 确认、ESC 退出、密码掩码 `*`、登录/注销/用户增删改全部保持（验收走既有手动用例）。
- **命中区域不收缩**：窗口按钮、Dock 图标、桌面图标、菜单项命中区域与改造前一致（阴影不参与命中、元素几何不缩小）。
- **可读性**：正文前景/背景沿用 TXT_ON_* 可读组合；柔和语义色与背景明度可辨；不新增信息展示、无明文密码回显。
- **越界容错**：构造含越界索引的 ICN1，验证按最近登记色降级、无乱码、风格不冲突。
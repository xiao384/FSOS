# 图形界面 UI 优化实现方案设计（Feature: ui_polish）

> 本文档将 `spec.md` 中的"圆角 UI 视觉统一 / 界面全面中文化 / 界面清晰度提升"三大需求
> 转化为 FSOS 图形界面子系统的增量技术设计方案，明确改造范围、接口契约与数据模型。

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 桌面/开始菜单/右键菜单/快捷键帮助/新手提示中文化 | 桌面图标标签、开始菜单磁贴、右键菜单、F1 帮助覆盖层、新手提示均使用中文常量 | `first/user/wm.c:103-184`（g_app/g_start/g_icons/g_ctx 数组）、`wm.c:701-717`（draw_help_overlay）、`wm.c:887-894`（draw_tip） | 100% |
| 中英混排文本绘制（ASCII 8×8 + 汉字 16×16，垂直居中） | `cjk_text` 已实现 ASCII 在 16px 汉字格内 +4px 垂直居中 | `first/user/cjk.c:88-100`（cjk_text）、`cjk.c:56-73`（draw_ascii） | 100% |
| 长文本省略号截断 | `cjk_text_ellipsis` 按字符安全截断并追加 ".." | `first/user/cjk.c:102-128` | 100% |
| 鼠标指针浅/深背景清晰可见 | 白身箭头 + 黑色 1px 描边 + 尾柄 | `first/user/wm.c:217-230`（draw_cursor） | 100% |
| 双缓冲与脏帧节流（无变化不重绘） | dirty 帧判定 + gfx_flip 翻页 | `first/user/wm.c:1153-1197` | 100% |
| 8bpp mode13h 与 VBE LFB 双模式适配 | gfx 核心统一 gfx_*_idx 接口，调色板 0..31 同步 | `first/kernel/drivers/gfx.c:20-54`（gfx_palette）、`gfx.h`、`vga.h:9-43` | 100% |
| 主题扩展色 21..31 统一登记 | COL_WALL_A..F / COL_ACCENT / COL_ACCENT_SOFT / COL_TASKBAR / COL_TASK_HI / COL_SHADOW 已在 vga.h 定义、gfx.c 同步真彩值 | `first/kernel/drivers/vga.h:31-43`、`first/kernel/drivers/gfx.c:42-53` | 100% |
| 窗口框架（标题栏/最小化/最大化/关闭/拖动/聚焦/z 序） | draw_window + win_hit + 主循环拖动逻辑 | `first/user/wm.c:514-580`（draw_window/win_hit）、`wm.c:1006-1129`（拖动与命中分发） | 100% |
| 对话框框架（表单/确认/按钮/输入框/标题栏/状态栏） | gui_dialog_form / gui_dialog_confirm / gui_button / gui_textbox / gui_title_bar / gui_status_bar | `first/user/gui.c:6-156`、`gui.h:9-31` | 100% |
| 汉字字库管理与缺字降级 | cjk_lookup 返回 NULL 时画空位 | `first/user/cjk.c:75-86`（draw_cjk）、`cjk_font.h` | 75% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 窗口外框圆角（非最大化） | draw_window 用 `fill+rect` 画直角外框 | 仅画矩形，无圆角原语；命中判定 win_hit 用矩形包围盒，未排除圆角外侧空白 | 新增圆角矩形绘制原语 `gfx_round_rect_idx`；draw_window 在未最大化时改用圆角填充；win_hit 增加圆角外侧空白判定 |
| 最大化窗口圆角退化（直角） | draw_window 已有 `a->maximized` 分支处理阴影 | 最大化时仅跳过阴影，未强制圆角半径=0 | draw_window 依据 maximized 选择圆角半径（0 或统一值） |
| 任务栏元素圆角（开始按钮/窗口按钮/时钟区） | draw_taskbar 用 `fill+rect` 画直角按钮 | 任务栏整体为矩形，按钮为直角 | draw_taskbar 中按钮改用圆角填充；任务栏整体保持直角（贴边） |
| 开始菜单面板与磁贴圆角 | draw_start_menu 用 `fill+rect` 画面板与磁贴 | 面板与磁贴均为直角 | draw_start_menu 面板与磁贴改用圆角；悬停高亮同步圆角 |
| 桌面图标高亮圆角 | draw_icons 用 `fill` 画高亮背景块 | 高亮块为直角 | draw_icons 高亮块改用圆角填充 |
| 右键菜单面板与悬停高亮圆角 | draw_context_menu 用 `fill+rect` 画面板与项 | 面板与项均为直角 | draw_context_menu 面板改用圆角；悬停项背景改用圆角 |
| 对话框面板/按钮/输入框圆角 | gui.c 全部用 `vga_fill_rect+vga_draw_rect` 画直角 | 面板、按钮、输入框、标题条均为直角 | gui_button/gui_textbox/gui_dialog_form/gui_dialog_confirm 改用圆角原语 |
| 帮助覆盖层圆角 | draw_help_overlay 用 `fill+rect` 画直角面板 | 面板为直角 | draw_help_overlay 面板改用圆角 |
| 登录界面中文化 | draw_login_list 使用英文常量（"FSOS Login"/"Select User:"/"User:"/"Role:"/"Password:"/"[ENTER] to input"/"UP/DOWN select..."） | 文案为英文，绘制走 vga_draw_text（仅 ASCII） | 替换为中文常量；改用 cjk_text 绘制以支持汉字；布局微调适配汉字 16px 宽 |
| 主界面中文化 | screen_main 使用英文（"WELCOME"/"Role: "/"Terminal"/"Users"/"Desktop"/"Tasks"/"Lock"） | 文案为英文，图标标签为英文 | 替换为中文常量；图标标签改用 cjk_text |
| 用户管理界面中文化 | draw_admin_list/screen_admin_add/screen_admin_edit 使用英文（"User Manager"/"Users:"/"Selected:"/"Username:"/"Password:"/"Admin(1/0):"/"Add User"/"Edit User"/"Delete User"/"OK"/"Cancel" 等） | 文案为英文 | 替换为中文常量；DialogField.label 改为中文 |
| 任务管理器中文化 | taskmgr.c 使用英文（"Task Manager"/"PERFORMANCE"/"CPU"/"MEM"/"Uptime"/"Procs"/"Run"/"PID NAME STATE CPU MEM"/分组标签/操作提示） | 文案为英文 | 替换为中文常量；列表表头与分组标签改用 cjk_text |
| 状态提示中文化（登录失败/无权限/添加成功等） | app.c 使用英文状态消息（"WRONG PASSWORD"/"NO PERMISSION: admin only"/"User added & saved" 等） | 状态消息为英文 | 替换为中文常量 |
| 圆角半径上限约束（≤短边/4） | 无半径约束机制 | 圆角原语尚未引入 | 圆角绘制原语内置半径上限保护：`r = min(r, min(w,h)/4)` |
| 悬停/焦点态圆角一致性 | 现有按钮三态仅颜色变化，无圆角 | 三态共用同一绘制函数，半径自然一致 | 圆角半径作为绘制参数传入，三态使用同一半径 |
| 文本对比组合集中声明 | 颜色对比散落在各绘制调用点（fg/bg 直接传常量） | 无集中可读对比组合表 | 新增主题头文件 `theme.h` 声明可读对比组合（如 TXT_ON_PANEL/TXT_ON_ACCENT） |
| 圆角/主题色/字体规格集中管理 | COL_* 散于 vga.h，圆角无定义，字体规格散于 cjk.h 与 wm.c | 视觉参数分散 | 新增 `theme.h` 集中声明圆角半径、对比组合、字体规格常量 |
| 缺字降级为可辨识占位符 | draw_cjk 在 cjk_lookup 返回 NULL 时仅画背景空位 | 空位不可辨识，与"等待验证的缺字"需求不符 | draw_cjk 缺字时绘制统一占位符（如方框 □ 或问号） |

### 1.1.3 需要新增的功能或接口

按业务模块分组：

**1) 图形核心圆角原语（`first/kernel/drivers/gfx.c` / `gfx.h`）**
- `gfx_round_rect_idx(x0, y0, x1, y1, r, idx)`：圆角矩形描边
- `gfx_fill_round_idx(x0, y0, x1, y1, r, idx)`：圆角矩形填充
- 输入：矩形坐标 + 圆角半径 + 调色板索引；输出：后台缓冲像素
- 核心逻辑：四角用四分之一圆弧像素填充，边用直线，半径自动钳制到 `min(w,h)/4`
- 依赖：现有 `gfx_pixel_idx` / `gfx_fill_idx` / `gfx_rect_idx`

**2) VGA 前端圆角原语（`first/kernel/drivers/vga.c` / `vga.h`）**
- `vga_fill_round_rect` / `vga_draw_round_rect`：委托到 gfx 圆角原语
- 依赖：gfx 圆角原语

**3) 主题集中声明（`first/user/theme.h`）**
- 圆角半径常量：`RADIUS_WINDOW` / `RADIUS_PANEL` / `RADIUS_CTRL`
- 可读对比组合：`TXT_ON_PANEL` / `TXT_ON_ACCENT` / `TXT_ON_TASKBAR` / `TXT_ON_WALL` 等
- 字体规格常量：`FONT_CJK_W` / `FONT_CJK_H` / `FONT_ASCII_W` / `FONT_ASCII_H` / `LINE_H`
- 输入：无；输出：编译期常量
- 依赖：vga.h 的 COL_* 索引

**4) 圆角命中判定助手（`first/user/wm.c` 内部静态）**
- `round_rect_hit(mx, my, x, y, w, h, r)`：判定点是否在圆角矩形内（排除四角外侧空白）
- 输入：鼠标坐标 + 矩形 + 半径；输出：1=命中，0=未命中
- 依赖：无

**5) 缺字占位符渲染（`first/user/cjk.c`）**
- 修改 `draw_cjk`：cjk_lookup 返回 NULL 时绘制占位符（如 16×16 方框）
- 输入：坐标 + fg/bg；输出：占位符像素
- 依赖：现有 gfx_fill_idx / gfx_rect_idx

## 1.2 存量功能详细分析

### 1.2.1 窗口绘制 `draw_window`（`wm.c:514-564`）

- **接口契约**：入参 `app_t* a, int focused`；副作用：写入后台缓冲
- **业务规则**：
  - 未最大化时画 1px 阴影偏移；客户区白底 + 描边；标题栏填充 + 文本；三个控制按钮（最小化/最大化/关闭）按 `win_btn_x` 计算位置，固定 12×11 按钮；客户区内容回调 `a->draw(x+2, y+TITLE_H+1, w-4, h-TITLE_H-3)`
- **扩展点**：`a->draw` 回调由各应用提供，圆角化不应改变客户区回调签名
- **约束**：标题栏高 `TITLE_H=18`，按钮在 `y+3..y+13`；圆角半径不得超过标题栏与按钮尺寸约束

### 1.2.2 窗口命中 `win_hit`（`wm.c:567-580`）

- **接口契约**：入参 `app_t* a, int mx, int my, int* what`；出参 `*what` ∈ {-1,0,1,2,3,4}；返回 1=命中窗口
- **业务规则**：矩形包围盒判定 → 按钮区判定 → 标题栏判定 → 客户区判定
- **约束**：圆角化后需在矩形包围盒命中后追加"圆角外侧空白排除"判定

### 1.2.3 对话框框架 `gui_dialog_form` / `gui_dialog_confirm`（`gui.c:49-156`）

- **接口契约**：入参标题/字段/按钮文案；返回 1=确定，0=取消
- **业务规则**：面板居中 + 标题条 + 字段循环 + 按钮循环；键盘 Tab/方向键切换焦点，Enter 确认，ESC 取消
- **扩展点**：DialogField.label 可改为中文；面板与按钮绘制可替换为圆角原语
- **约束**：面板宽度 210/220，字段行高 22，按钮 70×16；圆角半径不得超过按钮短边/4=4

### 1.2.4 中英混排 `cjk_text`（`cjk.c:88-100`）

- **接口契约**：入参 `x, y, s, fg, bg`；副作用：写入后台缓冲
- **业务规则**：UTF-8 解码 → CJK 判定 → ASCII 偏移 +4px 垂直居中 → 汉字 16×16
- **约束**：行距 `CJK_LINE_H=18`；ASCII 8px，汉字 16px；缺字画空位（需改为占位符）

### 1.2.5 调色板与主题色（`vga.h:9-43` / `gfx.c:20-54`）

- **接口契约**：COL_* 索引 0..31，gfx_palette 真彩值同步
- **业务规则**：0..15 VGA 标准色，16..20 旧界面色，21..31 桌面主题扩展色
- **约束**：spec 6.1.5 要求只能使用声明颜色；新增颜色须在 32+ 扩展并同步 vga.h/gfx.c

### 1.2.6 脏帧节流（`wm.c:1153-1197`）

- **接口契约**：每帧计算 dirty 标志，dirty=0 跳过整帧绘制
- **业务规则**：首帧/鼠标变化/按键/提示变化/应用 on_tick/右键菜单/强制重绘/RTC 变化均置 dirty
- **约束**：spec 4.1.2 要求圆角不得引入额外周期性重绘；圆角化改造不得破坏 dirty 判定

---

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

```plantuml
@startuml
!define RECTANGLE class
left to right direction

actor "用户" as U
rectangle "图形界面子系统（UI 优化特性）" as UI #lightblue {
    rectangle "主题层 (theme.h)" as TH
    rectangle "圆角原语层 (gfx/vga)" as RR
    rectangle "界面层 (wm/gui/app/taskmgr)" as W
    rectangle "文本层 (cjk)" as CJK
}
entity "显示适配器" as DISP
entity "PS/2 键盘" as KB
entity "PS/2 鼠标" as MS
entity "CMOS RTC" as RTC

U --> W : 操作
W --> TH : 读取半径/对比/字体
W --> RR : 圆角绘制
W --> CJK : 中文文本
RR --> DISP : 经 gfx_flip
CJK --> DISP : 经 gfx_flip
W --> KB : 按键
W --> MS : 指针
W --> RTC : 时间
@enduml
```

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
package "图形核心 (kernel/drivers)" {
    [gfx.c] : gfx_fill_round_idx\n gfx_round_rect_idx
    [vga.c] : vga_fill_round_rect\n vga_draw_round_rect
    [gfx.c] --> [vga.c] : 委托
}
package "用户界面 (user)" {
    [theme.h] : RADIUS_*\n TXT_ON_*\n FONT_*
    [wm.c] : draw_window(圆角)\n draw_taskbar(圆角)\n draw_start_menu(圆角)\n draw_context_menu(圆角)\n draw_help_overlay(圆角)\n draw_icons(圆角高亮)
    [gui.c] : gui_button(圆角)\n gui_textbox(圆角)\n gui_dialog_*(圆角面板)
    [app.c] : 中文文案
    [taskmgr.c] : 中文文案
    [cjk.c] : draw_cjk(缺字占位符)
}
[theme.h] <-- [wm.c] : 常量
[theme.h] <-- [gui.c] : 常量
[theme.h] <-- [app.c] : 常量
[theme.h] <-- [taskmgr.c] : 常量
[wm.c] --> [vga.c] : 圆角原语
[gui.c] --> [vga.c] : 圆角原语
[wm.c] --> [cjk.c] : cjk_text
[app.c] --> [cjk.c] : cjk_text (新增)
[taskmgr.c] --> [cjk.c] : cjk_text (新增)
@enduml
```

### 2.1.3 实现设计文档

**圆角半径选择策略（状态机）**

```plantuml
@startuml
state "直角 (r=0)" as R0
state "窗口圆角 (r=RADIUS_WINDOW)" as RW
state "面板圆角 (r=RADIUS_PANEL)" as RP
state "控件圆角 (r=min(RADIUS_CTRL, short/4))" as RC

[*] --> RW : 非最大化窗口
RW --> R0 : 最大化
R0 --> RW : 还原
[*] --> RP : 对话框/菜单/帮助面板
[*] --> RC : 按钮/输入框
RC --> RC : 三态切换 (半径不变)
@enduml
```

**圆角绘制流程（活动图）**

```plantuml
@startuml
start
:输入 (x0,y0,x1,y1,r,idx);
:r = min(r, min(w,h)/4);
if (r == 0) then (是)
    :gfx_fill_idx / gfx_rect_idx (直角);
else (否)
    :四角画 1/4 圆弧像素;
    :四边画直线;
    :内部填充;
endif
:写入后台缓冲;
stop
@enduml
```

**圆角命中判定流程**

```plantuml
@startuml
start
:输入 (mx,my, x,y,w,h,r);
if (点在矩形包围盒外) then (是)
    :return 0;
    stop
else (否)
    if (点在四角外侧空白区) then (是)
        :return 0;
    else (否)
        :return 1;
    endif
endif
stop
@enduml
```

## 2.2 接口设计

### 2.2.1 总体设计

| 接口分类 | 接口名 | 所在文件 | 稳定性 |
|---------|--------|---------|--------|
| 图形核心圆角原语 | gfx_fill_round_idx / gfx_round_rect_idx | kernel/drivers/gfx.h | 稳定 |
| VGA 前端圆角原语 | vga_fill_round_rect / vga_draw_round_rect | kernel/drivers/vga.h | 稳定 |
| 主题常量 | RADIUS_* / TXT_ON_* / FONT_* | user/theme.h | 稳定 |
| 圆角命中助手 | round_rect_hit（wm.c 内部静态） | user/wm.c | 实验 |
| 缺字占位符 | draw_cjk 内部分支 | user/cjk.c | 稳定 |

接口变更策略：本次为新增接口与存量接口参数化扩展（圆角半径作为绘制参数传入），不破坏既有调用方；存量 `vga_fill_rect` / `vga_draw_rect` 保留，圆角版本为新增。

### 2.2.2 接口清单

#### 2.2.2.1 图形核心圆角原语

**接口签名**
```c
void gfx_fill_round_idx(int x0, int y0, int x1, int y1, int r, uint8_t idx);
void gfx_round_rect_idx(int x0, int y0, int x1, int y1, int r, uint8_t idx);
```

**业务说明**：在后台缓冲绘制圆角矩形（填充/描边），半径 r=0 时退化为直角矩形。

**前置条件**：gfx_init 已完成；坐标在屏幕范围内。

**后置条件**：后台缓冲对应像素被写入；不触发 gfx_flip。

**异常映射**：r 超过短边/4 时内部钳制，不报错；越界像素由 put_px 裁剪。

**调用示例**
```c
gfx_fill_round_idx(x, y, x + w - 1, y + h - 1, RADIUS_WINDOW, COL_WHITE);
gfx_round_rect_idx(x, y, x + w - 1, y + h - 1, RADIUS_WINDOW, COL_ACCENT);
```

#### 2.2.2.2 VGA 前端圆角原语

**接口签名**
```c
void vga_fill_round_rect(int x0, int y0, int x1, int y1, int r, uint8_t c);
void vga_draw_round_rect(int x0, int y0, int x1, int y1, int r, uint8_t c);
```

**业务说明**：VGA 前端兼容层，委托到 gfx 圆角原语。

**前置条件**：vga_init / gfx_init 已完成。

**后置条件**：与 gfx 圆角原语等价。

**调用示例**
```c
vga_fill_round_rect(px0, py0, px1, py1, RADIUS_PANEL, COL_PANEL);
vga_draw_round_rect(px0, py0, px1, py1, RADIUS_PANEL, COL_LBLUE);
```

#### 2.2.2.3 主题常量（theme.h）

**接口签名**
```c
// 圆角半径（像素）
#define RADIUS_WINDOW   3   // 窗口外框（2~4 区间）
#define RADIUS_PANEL    3   // 对话框/菜单/帮助面板（2~4 区间）
#define RADIUS_CTRL     2   // 按钮/输入框（≤短边/4）

// 可读对比组合（fg, bg 调色板索引对）
#define TXT_ON_PANEL      COL_SHADOW,  COL_PANEL
#define TXT_ON_ACCENT     COL_WHITE,   COL_ACCENT
#define TXT_ON_TASKBAR    COL_SHADOW,  COL_TASKBAR
#define TXT_ON_WALL       COL_WHITE,   COL_WALL_F
#define TXT_ON_WHITE      COL_SHADOW,  COL_WHITE
#define TXT_ON_TITLE      COL_WHITE,   COL_ACCENT
#define TXT_ON_FIELD      COL_WHITE,   COL_FIELD
#define TXT_ON_HI         COL_WHITE,   COL_PANEL_HI

// 字体规格
#define FONT_CJK_W    16
#define FONT_CJK_H   16
#define FONT_ASCII_W  8
#define FONT_ASCII_H  8
#define LINE_H       18
```

**业务说明**：集中声明圆角半径、可读对比组合、字体规格，供所有界面模块引用。

**前置条件**：包含 vga.h（COL_* 依赖）。

**后置条件**：无（编译期常量）。

**调用示例**
```c
#include "theme.h"
vga_fill_round_rect(x, y, x+w, y+h, RADIUS_CTRL, COL_PANEL);
cjk_text(x, y, label, TXT_ON_PANEL);
```

#### 2.2.2.4 圆角命中助手（wm.c 内部静态）

**接口签名**
```c
static int round_rect_hit(int mx, int my, int x, int y, int w, int h, int r);
```

**业务说明**：判定鼠标点是否落在圆角矩形内（排除四角外侧空白三角区）。

**前置条件**：r 已钳制到 min(w,h)/4。

**后置条件**：返回 1=命中，0=未命中。

**调用示例**
```c
if (round_rect_hit(mx, my, a->x, a->y, a->w, a->h, a->maximized ? 0 : RADIUS_WINDOW)) {
    // 命中窗口
}
```

#### 2.2.2.5 缺字占位符（cjk.c 内部）

**接口签名**：修改 `static void draw_cjk(int x, int y, uint32_t cp, uint8_t fg, uint8_t bg)` 内部分支

**业务说明**：cjk_lookup 返回 NULL 时，绘制 16×16 方框占位符（fg 描边 + bg 填充）。

**前置条件**：无

**后置条件**：缺字位置可见且可辨识。

**调用示例**：内部逻辑，无外部调用。

## 2.3 数据模型

### 2.3.1 设计目标

1. 支持圆角矩形作为界面元素的基本几何形状，与现有直角矩形共存
2. 支持主题参数（半径/对比/字体）集中声明与编译期常量替换
3. 保持与存量调色板（0..31）兼容，不引入新颜色索引
4. 缺字状态可辨识，与正常字符统一参与布局

### 2.3.2 模型实现

```plantuml
@startuml
class "圆角矩形" as RRect {
    +x0, y0, x1, y1 : int
    +r : int
    +idx : uint8_t
    +fill() : void
    +stroke() : void
    +hit(mx, my) : int
}
class "主题参数" as Theme {
    +RADIUS_WINDOW : int = 3
    +RADIUS_PANEL : int = 3
    +RADIUS_CTRL : int = 2
    +TXT_ON_* : (fg, bg)
    +FONT_* : int
}
class "窗口" as App {
    +x, y, w, h : int
    +maximized : int
    +radius() : int
}
class "对话框" as Dialog {
    +px0, py0, pw, ph : int
    +radius : int = RADIUS_PANEL
}
class "文本片段" as Text {
    +s : const char*
    +fg, bg : uint8_t
    +ellipsis(max_w) : int
}

RRect --> Theme : r 来自
App --> RRect : 外框
App --> Theme : radius() 依 maximized
Dialog --> RRect : 面板
Dialog --> Theme : radius
Text --> Theme : fg/bg 来自 TXT_ON_*
@enduml
```

**对象创建与销毁策略**
- 圆角矩形：无独立对象，作为绘制函数参数瞬时使用
- 主题参数：编译期常量，无运行时对象
- 窗口：沿用现有 `app_t` 结构，`radius()` 为内联计算（maximized?0:RADIUS_WINDOW）
- 对话框：沿用现有局部变量，圆角半径取 RADIUS_PANEL
- 文本片段：沿用现有 `const char*` 字面量，对比组合来自主题宏

**持久化策略**
- 本特性无新增持久化数据；主题参数为编译期常量，不写入磁盘
- 界面文案为 `const char*` 字面量，随代码编译进内核镜像

**与存量数据兼容策略**
- 调色板索引 0..31 保持不变，本特性不新增颜色
- `app_t` 结构字段不变，圆角半径通过 `maximized` 字段在线计算
- DialogField 结构不变，`label` 字段改为中文常量指针
- cjk_text / cjk_text_ellipsis 签名不变，内部缺字处理增强
# 文件管理器现代化 UI 实现方案设计

> 组件名称：`filemgr_modern_ui`
> 所属系统：FSOS 桌面操作系统
> 改造对象：`first/user/filemgr.c` / `first/user/filemgr.h`
> 设计依据：`.codeartsdoer/specs/filemgr_modern_ui/spec.md`
> 视觉基调：深色半透明亚克力 + 圆角 + 柔和阴影 + 蓝色强调（#4a9eff）的极简现代风

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

存量代码 `filemgr.c`（356 行）已实现文件管理器的基础骨架，以下需求与存量代码完全或高度匹配，可直接复用：

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 5.1 窗口四区布局（工具栏/侧边栏/主内容区/状态栏） | 四区布局已存在，FM_HDR_H/FM_SIDE_W/FM_FOOT_H 划分 | filemgr.c:23-27, 152-203 | 75% |
| 5.3 面包屑路径栏按层级展示 | g_crumb_x/g_crumb_w 数组 + draw 中逐级渲染 | filemgr.c:51, 169-173 | 75% |
| 5.4 列表视图（名称+大小/类型两列、行高、图标、选中高亮、滚动、空目录提示） | 列表渲染循环 + fm_isdir/fm_isup + 选中行 fill_round | filemgr.c:177-187 | 75% |
| 5.8 文件打开与目录进入（Enter/双击、子目录进入、上级返回、层级上限 8） | fm_enter/fm_up + 双击检测 g_last_row_time | filemgr.c:94-112, 348-351 | 100% |
| 5.10 文件重命名（F2/右键、预填原名、Enter 确认、Esc 取消） | g_fm_mode=1,g_fm_op=0 输入模式 + fs_rename_in | filemgr.c:257-263, 275-280 | 100% |
| 5.11 文件删除（Del 二次确认、文件/空文件夹删除、非空拒绝、取消确认） | g_fm_confirm/g_fm_delidx + fs_remove_in/fs_rmdir | filemgr.c:245-254, 281-286 | 100% |
| 5.12 新建文件与文件夹（快捷键/右键、Enter 确认、Esc 取消、重名拒绝、新建文件后打开编辑器） | g_fm_op=1/2 + fs_write_in/fs_mkdir + wm_launch_app(5) | filemgr.c:214-221, 287-292 | 100% |
| 5.13 右键上下文菜单（弹出、文件/文件夹/空白处菜单、边界调整、点击外关闭、WM 关闭） | filemgr_on_rmouse + fm_ctx_rect + filemgr_close_ctx | filemgr.c:145-151, 298-330 | 75% |
| 5.14 状态栏（底部单行、默认项数提示、消息优先） | 状态栏渲染 + g_fm_msg + set_msg | filemgr.c:188-190, 68 | 75% |
| 5.15 视觉风格（主题令牌查询、双缓冲、圆角） | theme_get_color_idx + gfx_fill_idx + fill_round | filemgr.c:31, 154, 156 | 75% |
| 6.2 目录导航状态（当前目录 LBA、祖先栈、深度、路径名栈） | g_fm_dir/g_fm_stack[8]/g_fm_depth/g_fm_path[8] | filemgr.c:54-57 | 100% |
| 6.4 操作状态（输入模式、输入内容、删除确认态、上下文菜单态） | g_fm_mode/g_fm_op/g_fm_input/g_fm_confirm/g_fm_ctx | filemgr.c:41-64 | 100% |

### 1.1.2 需要扩展的功能

以下需求与存量代码部分匹配，需在现有基础上改造扩展：

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 5.1.1 三栏布局响应式（窗口宽度低于阈值时侧边栏自动隐藏） | FM_SIDE_W 宏仅按 `g_fm_w>=480?110:0` 二值判断 | 缺少可配置阈值常量与主内容区左边界联动；阈值硬编码在宏内 | 抽取 `FM_SIDEBAR_THRESHOLD` 常量，侧边栏宽度改为运行时函数 `fm_sidebar_w()` 计算，主内容区 lx/lw 联动 |
| 5.1.2 区域尺寸规则（工具栏/侧边栏/状态栏尺寸取自主题令牌） | FM_HDR_H=36、FM_FOOT_H=30 硬编码 | 硬编码视觉常量违反 spec 4.4.1/5.15.1 | 改为 `theme_get_metric(METRIC_TITLE_HEIGHT)` 等令牌查询，保留宏名做兼容委托 |
| 5.3.1 工具栏组成（后退按钮+面包屑+视图切换+搜索框） | 工具栏仅含"上级/新建/文件夹/刷新"四按钮 + 面包屑 | 缺独立后退按钮（现混在四按钮中）、缺视图切换按钮、缺搜索框 | 重构工具栏为四段式布局：后退按钮区 | 面包屑区 | 视图切换区 | 搜索框区 |
| 5.3.4 面包屑省略规则（超宽时截断中间层级保留首尾） | 面包屑逐级渲染，超宽时仅做单级 ellipsis 截断 | 缺少整体宽度评估与中间层级省略逻辑 | 新增 `fm_crumb_layout()` 预计算各级宽度，超宽时标记中间级为省略态 |
| 5.3.5 后退按钮禁用规则（根目录时禁用） | 后退混在四按钮中，根目录时仅 control_set_enabled(0) | 逻辑已存在但按钮身份不独立，搜索框/视图切换加入后需重新编排 | 后退按钮独立为 CTRL_BUTTON id=FM_BTN_BACK，禁用态由 g_fm_depth==0 驱动 |
| 5.4.1 列表视图列头标题（名称/大小·类型） | 已有列头文字 "名称"/"大小 / 类型" | 列头无视觉分隔与对齐规范，大小列右对齐未严格实现 | 列头区独立绘制，名称列左对齐、大小列右对齐，列头底加分隔线 |
| 5.4.5 选择高亮（选中行以高亮背景） | 选中行用 COLOR_HOVER 背景 | spec 5.15.4 要求选中用强调色或悬停色；现仅用 hover 色 | 选中行改用 COLOR_ACCENT_SOFT 背景，文字保持高对比 |
| 5.13.2/3 右键菜单含复制/移动项 | 菜单含打开/改名/删除/新建/刷新/上级 | 缺复制(8)/移动(9)/粘贴(10) 菜单项动作 | 扩展 g_fm_ctx_act 动作枚举，filemgr_ctx_exec 增加分支 |
| 5.14.4 磁盘容量展示 | app_gb 函数已存在，但仅在状态栏拼接 | spec 要求侧边栏设备区展示容量 | 侧边栏设备分组渲染时调用 app_gb 输出容量标签 |
| 5.15.1 主题令牌全覆盖 | 部分硬编码（FM_HDR_H=36, FM_FOOT_H=30, bw=96, 24px 菜单项高） | 违反"禁止硬编码视觉常量" | 全部替换为 theme_get_metric/theme_get_padding/theme_get_radius 查询 |

### 1.1.3 需要新增的功能或接口

以下需求在存量代码中完全没有对应实现，需新增：

**模块 A：侧边栏导航子系统（spec 5.2）**
- 收藏位置分组（桌面/文档/下载/根目录四个入口）——输入：入口点击事件；输出：目录跳转；核心逻辑：维护入口表 `fm_sidebar_entry[]`，点击时调用 `fm_navigate_to(lba, path)`。
- 设备分组（系统磁盘入口 + 总容量标签）——输入：磁盘容量查询；输出：容量字符串渲染；核心逻辑：调用 `fs_stats_total` + `app_gb` 格式化。
- 当前位置高亮态——输入：当前 g_fm_dir；输出：匹配入口的高亮渲染；核心逻辑：遍历入口表比较 LBA。
- 依赖：VFS（fs_subdir_lba 定位收藏目录）、Theme（高亮色）。

**模块 B：图标视图（spec 5.5）**
- 网格排列渲染——输入：文件项数组 + 主内容区几何；输出：图标网格画面；核心逻辑：按列数计算行列位置，每项绘制图标 + 名称标签。
- 图标视图选中与滚动——输入：方向键/鼠标；输出：选中项高亮 + 视区滚动；核心逻辑：选中索引映射到网格坐标，超出视区时调整 g_fm_top。
- 图标视图双击打开——复用现有双击检测逻辑，打开行为与列表视图一致。
- 依赖：shell.h（draw_icon_big）、Theme（图标尺寸令牌 METRIC_ICON_SIZE）。

**模块 C：视图模式切换（spec 5.6）**
- 视图模式状态 `g_fm_view`（0=列表，1=图标）——会话内持久，导航不重置。
- 视图切换按钮（工具栏）——输入：按钮点击；输出：切换 g_fm_view 并重绘主内容区。
- 依赖：无外部模块，纯内部状态。

**模块 D：搜索过滤（spec 5.7）**
- 搜索框控件（工具栏）——输入：键盘字符；输出：关键字字符串 g_fm_search[]。
- 过滤渲染——输入：g_fm_search + 文件项数组；输出：仅匹配项的显示列表；核心逻辑：维护"显示索引→真实索引"映射表 `g_fm_visible[]`，列表渲染/选中/操作均经此映射。
- 无匹配提示——主内容区中央显示"无匹配结果"。
- 依赖：cjk.h（不区分大小写包含匹配）。

**模块 E：文件复制与移动（spec 5.9）**
- 剪贴板状态 `g_fm_clip`（源文件名 + 源目录 LBA + 操作类型[复制/移动]）。
- 复制/移动入口（右键菜单 + 快捷键 Ctrl+C/Ctrl+X）——记录源信息。
- 粘贴操作（右键菜单"粘贴" + Ctrl+V）——输入：剪贴板源 + 当前目录；输出：VFS 复制或移动；核心逻辑：fs_read_in 源 → fs_write_in 目标（复制）或 fs_write_in + fs_remove_in（移动），重名拒绝。
- 依赖：VFS（fs_read_in/fs_write_in/fs_remove_in）。

**模块 F：工具栏搜索框与视图切换按钮的鼠标/键盘事件路由**
- 工具栏区域细分命中判定——输入：鼠标坐标；输出：命中的工具栏子区域；核心逻辑：扩展 filemgr_on_mouse 工具栏分支，按子区域分发到搜索框/视图切换/后退/面包屑。
- 依赖：control.h（CTRL_TEXTBOX 用于搜索框）。

## 1.2 存量功能详细分析

### 1.2.1 文件管理器绘制契约（filemgr_draw）

**接口契约**：
- 入参：`(int x, int y, int w, int h)` —— 窗口在工作区内的左上角坐标与宽高（逻辑像素）。
- 出参：无（绘制写入 gfx 后台缓冲，由 WM 合成器调用 gfx_flip 上屏）。
- 副作用：更新 `g_fm_x/g_fm_y/g_fm_w/g_fm_h/g_fm_list0/g_fm_listH/g_fm_listX/g_fm_listW` 等几何缓存，供 on_mouse 命中判定使用。
- 异常：无显式异常返回；目录列举失败时 g_fm_n=0，渲染空目录提示。

**业务规则**：
1. 几何缓存必须在 draw 中刷新，因为 on_mouse 依赖上次 draw 记算的列表区边界。
2. 滚动位置 g_fm_top 在 draw 中根据 g_fm_sel 校正（filemgr.c:178-179），保证选中行可见。
3. 绘制顺序：面板底色 → 工具栏 → 侧边栏 → 面包屑 → 列头 → 列表行 → 状态栏 → 模态对话框 → 右键菜单（后绘制者覆盖先绘制者，符合 z 序）。

**约束**：
- 必须使用双缓冲：所有绘制经 gfx_fill_idx/gfx_fill_round_rgb_aa 等写入后台缓冲，本函数不调用 gfx_flip（由 WM 统一翻转）。
- 主题令牌在函数入口批量查询（filemgr.c:154），避免循环内重复查询。

### 1.2.2 键盘事件契约（filemgr_key）

**接口契约**：
- 入参：`(int k)` —— 键码（ASCII 字符或 kb.h KEY_* 常量）。
- 出参：`int` —— 1=事件已消费，0=未消费（当前实现始终返回 1）。
- 副作用：修改导航状态/选中/输入/删除确认/上下文菜单等全局状态。

**业务规则**：
1. 输入模式（g_fm_mode==1）优先拦截所有键事件，构建输入字符串，Enter 提交/Esc 取消/退格删除。
2. 常规模式下按键分支：u/退格=上级，方向键/w/s=移动选中，Home/End=首末，Enter/o=打开，Del/d=删除，n=新建文件，b=新建文件夹，F2/m=重命名，r/R/F5/f=刷新。
3. 删除二次确认：首次 Del 置 g_fm_confirm=1，再次 Del 且 g_fm_sel==g_fm_delidx 方执行；任何移动选中操作取消确认态。

**扩展点**：
- 输入模式分支可扩展支持搜索框输入（新增 g_fm_op=3 搜索态，或独立搜索框控件走 control_on_key）。
- 常规模式可扩展 Ctrl+C/Ctrl+X/Ctrl+V 复制/移动/粘贴快捷键。

**约束**：
- 始终返回 1（消费事件），保证文件管理器作为前台应用时不让按键泄露到 WM。
- 输入字符串长度钳制在 FS_NAME_SZ-1。

### 1.2.3 鼠标事件契约（filemgr_on_mouse / filemgr_on_rmouse）

**接口契约**：
- `filemgr_on_mouse(mx, my, ldown)`：左键事件。ldown=1 按下，ldown=0 释放。返回 1=消费。
- `filemgr_on_rmouse(mx, my)`：右键按下事件。返回 1=消费。
- 副作用：修改选中/上下文菜单/触发打开。

**业务规则**：
1. 模态输入模式（g_fm_mode）消费所有背景点击（filemgr.c:333）。
2. 右键菜单打开时，点击菜单内执行对应动作，点击菜单外关闭菜单。
3. 工具栏命中：按 bw=g_fm_w/4 等分判定按钮索引（filemgr.c:340）——此逻辑在新增搜索框/视图切换后需重构。
4. 面包屑命中：遍历 g_crumb_x/g_crumb_w 判定点击哪一级（filemgr.c:341）。
5. 侧边栏命中：当前仅"系统文件"单一入口热区（filemgr.c:342）——需扩展为多入口。
6. 列表区命中：计算行号 `(my-g_fm_list0)/FM_ROW_H + g_fm_top`，400ms 内同行二次点击触发打开。

**约束**：
- 命中判定依赖 draw 缓存的几何变量，因此 draw 必须在 on_mouse 之前至少调用一次。
- 双击时间窗口 400ms（g_last_row_time + 400）为硬编码，可保留（属交互时序非视觉常量）。

### 1.2.4 目录导航状态机（fm_enter / fm_up / fm_refresh）

**状态变量**：`g_fm_dir`（当前目录 LBA）、`g_fm_stack[8]`（祖先 LBA 栈）、`g_fm_path[8][FS_NAME_SZ]`（祖先名栈）、`g_fm_depth`（深度 0-8）。

**状态流转**：
- 进入子目录：深度+1，当前目录压栈，dir 更新为子目录 LBA，sel/top 归零，refresh。
- 返回上级：深度-1，dir 弹栈，sel/top 归零，refresh。
- refresh：清空列表，非根目录插入 ".." 项，调用 fs_list_in 填充，逐项查 fs_size_in 取大小。

**不变量**：
- `g_fm_depth == 0` 当且仅当 `g_fm_dir == LBA_FS_DIR`（根目录）。
- `g_fm_stack[i]` 是从根到当前目录第 i 级祖先的 LBA。
- 层级上限 8：fm_enter 在 `g_fm_depth >= 8` 时拒绝并提示。

**约束**：
- 祖先栈深度固定 8（与 spec 6.2.3 一致），不可动态扩展。
- refresh 后 g_fm_confirm/g_fm_delidx/g_fm_ctx 归零，避免悬空确认态。

### 1.2.5 右键上下文菜单（filemgr_on_rmouse / filemgr_ctx_exec）

**接口契约**：
- 菜单动作枚举：1=打开/进入，2=改名，3=删除，4=新建文件，5=刷新，6=新建文件夹，7=上级。需扩展：8=复制，9=移动，10=粘贴。
- 菜单几何：fm_ctx_rect 计算菜单矩形，超窗口边界时钳制回窗口内（filemgr.c:145-151）。

**业务规则**：
- 右键在文件上：打开/改名/删除/新建文件/刷新。
- 右键在文件夹上：进入/改名/删除/新建文件夹/刷新。
- 右键在 ".." 上：仅进入上级（禁止改名/删除/复制/移动）。
- 右键在空白处：上级（非根时）/新建文件/新建文件夹/刷新。需扩展：粘贴（剪贴板非空时）。

**约束**：
- 菜单项数上限 8（g_fm_ctx_act[8]），新增复制/移动/粘贴后需扩容至 12 或动态计算。
- filemgr_close_ctx 由 WM 在打开其他菜单时调用，保证全局唯一菜单。

---
# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

文件管理器作为 WM 托管的应用窗口，其上下文交互关系如下：

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam rectangle {
    BackgroundColor #1e1e2e
    FontColor #ffffff
}

actor "桌面用户" as User

rectangle "窗口管理器\n(WM)" as WM {
    rectangle "合成器\n(gfx_flip)" as COMP
}

rectangle "文件管理器\n(filemgr)" as FM {
    rectangle "工具栏" as TB
    rectangle "侧边栏" as SB
    rectangle "主内容区\n(列表/图标视图)" as CA
    rectangle "状态栏" as ST
    rectangle "右键菜单" as CTX
    rectangle "模态输入框" as MOD
}

rectangle "主题系统\n(theme_api)" as TH
rectangle "控件库\n(control)" as CTL
rectangle "VFS\n(filesys)" as VFS
rectangle "编辑器\n(editor)" as ED
rectangle "图标渲染\n(shell)" as SH

User --> WM : 键盘/鼠标
WM --> FM : draw(x,y,w,h) / key(k) / on_mouse / on_rmouse
FM --> TH : 查询颜色/圆角/间距/字体令牌
FM --> CTL : control_init/draw (按钮/搜索框/对话框)
FM --> VFS : fs_list_in / fs_subdir_lba / fs_rename_in /\nfs_remove_in / fs_mkdir / fs_rmdir / fs_read_in / fs_write_in
FM --> SH : draw_icon_big (文件夹/文件图标)
FM --> WM : wm_launch_app(5) 打开编辑器
WM --> ED : 启动并传文件定位
FM --> COMP : 绘制写入后台缓冲 (隐式, 经 gfx_* 调用)
COMP --> User : gfx_flip 上屏

note right of FM : 所有绘制写入 gfx 后台缓冲\n本组件不调用 gfx_flip\n由 WM 合成器统一翻转
@enduml
```

**通信协议与调用频率**：
- WM → FM：draw 每帧调用（约 30-60fps），key/on_mouse 仅在事件发生时调用。
- FM → VFS：fm_refresh 时 fs_list_in + 逐项 fs_size_in（目录项上限 64，单次刷新最多 64 次 VFS 调用）。
- FM → TH：draw 入口批量查询约 8 个令牌，避免循环内重复查询。
- FM → WM：仅打开文件时 wm_launch_app(5) 一次。

### 2.1.2 服务/组件总体架构

文件管理器内部按职责划分为六个逻辑模块，全部驻留在 `filemgr.c` 单文件内（静态函数 + 静态全局状态），不拆分为多文件以保持与现有 WM app_t 回调契约的编译单元一致性：

```plantuml
@startuml
skinparam component {
    BackgroundColor #1e1e2e
    FontColor #ffffff
    BorderColor #4a9eff
}

package "filemgr.c (单编译单元)" {

    component "布局模块\n(fm_layout)" as LAY
    component "工具栏模块\n(fm_toolbar)" as TB
    component "侧边栏模块\n(fm_sidebar)" as SB
    component "主内容区模块\n(fm_content)" as CA
    component "视图模块\n(fm_listview / fm_iconview)" as VIEW
    component "搜索过滤模块\n(fm_search)" as SEARCH
    component "文件操作模块\n(fm_ops)" as OPS
    component "右键菜单模块\n(fm_ctxmenu)" as CTX
    component "状态栏模块\n(fm_statusbar)" as ST
    component "导航状态机\n(fm_nav)" as NAV
    component "剪贴板模块\n(fm_clipboard)" as CLIP

    component "公共状态\n(g_fm_*)" as STATE
}

component "theme_api" as TH
component "control" as CTL
component "filesys (VFS)" as VFS
component "shell (图标)" as SH
component "gfx (双缓冲)" as GFX

LAY --> STATE : 读写几何缓存
TB --> STATE : 读写工具栏状态
TB --> CTL : 搜索框/按钮控件
TB --> NAV : 后退/面包屑跳转
SB --> STATE : 读写侧边栏高亮
SB --> VFS : 定位收藏目录 LBA
SB --> TH : 容量标签颜色
VIEW --> STATE : 读写选中/滚动
VIEW --> SH : draw_icon_big
VIEW --> TH : 行高/图标尺寸令牌
SEARCH --> STATE : 读写 g_fm_search / g_fm_visible
SEARCH --> VIEW : 触发过滤重绘
OPS --> VFS : 文件 CRUD
OPS --> NAV : 操作后 refresh
CTX --> OPS : 执行菜单动作
CTX --> CLIP : 复制/移动/粘贴
ST --> STATE : 读取消息/项数
NAV --> STATE : 读写目录栈
NAV --> VFS : fs_list_in / fs_subdir_lba
CLIP --> VFS : fs_read_in / fs_write_in / fs_remove_in

LAY ..> GFX : 绘制面板底色
VIEW ..> GFX : 绘制行列/图标网格
@enduml
```

**模块职责说明**：

| 模块 | 职责 | 关键函数（snake_case） | 状态依赖 |
|------|------|----------------------|---------|
| fm_layout | 计算四区几何，响应式侧边栏宽度 | `fm_sidebar_w()`, `fm_layout_compute()` | g_fm_w, g_fm_h |
| fm_toolbar | 工具栏渲染与事件路由（后退/面包屑/视图切换/搜索框） | `fm_toolbar_draw()`, `fm_toolbar_hit()` | g_fm_depth, g_fm_view, g_fm_search |
| fm_sidebar | 侧边栏渲染（收藏位置/设备分组/高亮/容量） | `fm_sidebar_draw()`, `fm_sidebar_hit()` | g_fm_dir |
| fm_content | 主内容区分发到列表或图标视图，处理空/无匹配提示 | `fm_content_draw()`, `fm_content_hit()` | g_fm_view, g_fm_visible |
| fm_listview / fm_iconview | 两种视图的渲染与命中 | `fm_listview_draw()`, `fm_iconview_draw()` | g_fm_sel, g_fm_top |
| fm_search | 搜索关键字维护与过滤索引表构建 | `fm_search_update()`, `fm_search_filter()` | g_fm_search, g_fm_visible[] |
| fm_ops | 文件操作（重命名/删除/新建/复制/移动/粘贴） | `fm_op_rename()`, `fm_op_delete()`, `fm_op_paste()` | g_fm_mode, g_fm_clip |
| fm_ctxmenu | 右键菜单构建/渲染/执行 | `fm_ctxmenu_build()`, `fm_ctxmenu_exec()` | g_fm_ctx, g_fm_ctx_act[] |
| fm_statusbar | 状态栏渲染（消息/项数/快捷键提示） | `fm_statusbar_draw()` | g_fm_msg, g_fm_n |
| fm_nav | 目录导航状态机（进入/上级/跳转/刷新） | `fm_nav_enter()`, `fm_nav_up()`, `fm_nav_goto()` | g_fm_dir, g_fm_stack, g_fm_depth |
| fm_clipboard | 复制/移动源记录 | `fm_clip_set()`, `fm_clip_clear()` | g_fm_clip |

**配置项及取值策略**：

| 配置项 | 取值来源 | 默认值 | 说明 |
|--------|---------|--------|------|
| FM_SIDEBAR_THRESHOLD | 主题令牌 PADDING_LG × 常数 | 480px | 窗口宽度低于此值时侧边栏隐藏 |
| FM_SIDEBAR_W | theme_get_padding(PADDING_PANEL) × 常数 | 110px | 侧边栏宽度 |
| FM_TOOLBAR_H | theme_get_metric(METRIC_TITLE_HEIGHT) | 36px | 工具栏高度 |
| FM_STATUSBAR_H | theme_get_metric(METRIC_ROW_HEIGHT) | 30px | 状态栏高度 |
| FM_ROW_H | theme_get_metric(METRIC_ROW_HEIGHT) | 动态 | 列表行高 |
| FM_ICON_SIZE | theme_get_metric(METRIC_ICON_SIZE) | 32px | 图标视图图标尺寸 |
| FM_ICON_GAP | theme_get_padding(PADDING_MD) | 12px | 图标网格间距 |
| FM_CRUMB_SEP | 16px (字符宽度) | 16px | 面包屑分隔符宽度 |
| FM_DOUBLE_CLICK_MS | 400 | 400ms | 双击时间窗口（交互时序，非视觉常量） |
| FM_MAX_DEPTH | 8 | 8 | 目录层级上限（与 g_fm_stack 容量一致） |

### 2.1.3 实现设计文档

#### 2.1.3.1 目录导航状态机

目录导航是文件管理器的核心状态流转，以下状态机描述导航各状态与迁移条件：

```plantuml
@startuml
title 目录导航状态机

state "根目录\n(depth=0)" as ROOT
state "子目录\n(0<depth<8)" as SUB
state "层级上限\n(depth=8)" as MAX
state "输入模式\n(改名/新建)" as INPUT
state "删除确认态" as DELCONF
state "右键菜单态" as CTX
state "搜索过滤态" as SEARCH

[*] --> ROOT : filemgr_open

ROOT --> SUB : fm_nav_enter(name)\n[子目录存在]
SUB --> SUB : fm_nav_enter(name)\n[depth<8 且子目录存在]
SUB --> ROOT : fm_nav_up()\n[depth==1]
SUB --> SUB : fm_nav_up()\n[depth>1]
SUB --> MAX : fm_nav_enter(name)\n[depth==8 → 拒绝提示]
MAX --> SUB : fm_nav_up()

ROOT --> INPUT : F2/n/b/右键改名/新建
SUB --> INPUT : F2/n/b/右键改名/新建
INPUT --> ROOT : Enter 确认 / Esc 取消
INPUT --> SUB : Enter 确认 / Esc 取消

ROOT --> DELCONF : Del (非..项)
SUB --> DELCONF : Del (非..项)
DELCONF --> ROOT : 再次 Del / 其他操作取消
DELCONF --> SUB : 再次 Del / 其他操作取消

ROOT --> CTX : 右键单击
SUB --> CTX : 右键单击
CTX --> ROOT : 点击外部/Esc/WM关菜单
CTX --> SUB : 点击外部/Esc/WM关菜单

ROOT --> SEARCH : 搜索框获焦输入
SUB --> SEARCH : 搜索框获焦输入
SEARCH --> ROOT : 清空搜索框
SEARCH --> SUB : 清空搜索框

note right of MAX : 层级上限保护\ng_fm_stack[8] 固定容量\n超出时提示"目录层级过深"
note right of DELCONF : 二次确认机制\ng_fm_confirm + g_fm_delidx\n任何移动选中取消确认
note right of SEARCH : 过滤不改变 g_fm_dir\n仅构建 g_fm_visible[] 映射\n清空后恢复全量显示
@enduml
```

#### 2.1.3.2 工具栏事件路由流程

工具栏从左至右分为四个子区域，鼠标/键盘事件需按子区域分发：

```plantuml
@startuml
title 工具栏事件路由

start
:接收鼠标 (mx, my);
if (my 在工具栏高度内?) then (是)
  if (mx 在后退按钮区?) then (是)
    :g_fm_depth>0 ? fm_nav_up() : 禁用;
  elseif (mx 在面包屑区?) then (是)
    :遍历 g_crumb_x/g_crumb_w;
    :命中第 K 级 → fm_nav_goto(K);
  elseif (mx 在视图切换区?) then (是)
    :g_fm_view ^= 1\n(列表 ↔ 图标);
  elseif (mx 在搜索框区?) then (是)
    :control_on_mouse(搜索框);
  else (否)
    :未命中;
  endif
else (否)
  :转入侧边栏/内容区判定;
endif
stop
@enduml
```

#### 2.1.3.3 搜索过滤流程

搜索过滤维护"显示索引 → 真实索引"映射表，所有列表渲染与选中操作经此映射间接访问文件项：

```plantuml
@startuml
title 搜索过滤流程

start
:用户在搜索框键入字符;
:更新 g_fm_search[];
:fm_search_filter();
note right
  遍历 g_fm_names[0..g_fm_n-1]
  不区分大小写包含匹配
  命中项的真实索引追加到 g_fm_visible[]
end note
:重置 g_fm_sel=0, g_fm_top=0;
if (g_fm_visible 数 == 0?) then (是)
  :主内容区显示"无匹配结果";
else (否)
  :主内容区按 g_fm_visible 渲染;
endif
:触发重绘;
stop

note bottom
  当 g_fm_search 为空时:
  g_fm_visible[i] = i (恒等映射)
  即恢复全量显示
end note
@enduml
```

#### 2.1.3.4 复制/移动/粘贴事务设计

复制/移动涉及跨目录数据一致性，采用"读源 → 写目标 → （移动时）删源"的顺序，每步校验失败则中止并提示：

```plantuml
@startuml
title 粘贴操作事务

start
:用户在目标目录执行粘贴;
if (g_fm_clip 非空?) then (是)
  if (源文件仍存在?) then (是)
    if (目标目录无同名?) then (是)
      if (目标目录未满?) then (是)
        :fs_read_in(源目录, 源名) → buf;
        :fs_write_in(目标目录, 源名, buf);
        if (操作为移动?) then (是)
          :fs_remove_in(源目录, 源名);
          :fm_clip_clear();
        else (否)
          :保留剪贴板 (可多次粘贴);
        endif
        :fm_refresh();
        :提示"已粘贴";
      else (否)
        :提示"目标目录已满";
      endif
    else (否)
      :提示"目标已存在同名文件";
    endif
  else (否)
    :提示"源文件不存在";
    :fm_clip_clear();
  endif
else (否)
  :提示"剪贴板为空";
endif
stop
@enduml
```

**事务边界**：FSOS VFS 无事务原语，采用"先写后删"顺序。移动操作中若写目标成功但删源失败，会产生副本——此为可接受降级（用户可手动删除源），优于"先删后写"可能的数据丢失。重名/目录满检查在写之前执行，避免无效写入。

---
## 2.2 接口设计

### 2.2.1 总体设计

**接口分类依据**：文件管理器接口分为两类——(1) 对外公共契约（WM 回调），签名不可变；(2) 内部静态函数，按模块组织，仅本编译单元可见。

**接口变更策略**：
- 公共契约（filemgr.h）：**零变更**。六个函数签名完全保留，确保 WM app_t 回调表无需修改。所有新增能力通过内部状态扩展实现，对 WM 透明。
- 内部接口：新增约 20 个静态函数，按 2.1.2 模块划分。内部函数命名统一 `fm_<模块>_<动作>` 前缀。

**接口清单总览**：

| 接口 | 类别 | 签名稳定性 | 说明 |
|------|------|-----------|------|
| filemgr_open | 公共·WM回调 | 稳定（不变） | 打开/初始化文件管理器 |
| filemgr_draw | 公共·WM回调 | 稳定（不变） | 绘制（内部重构，签名不变） |
| filemgr_key | 公共·WM回调 | 稳定（不变） | 键盘事件（内部扩展分支，签名不变） |
| filemgr_on_mouse | 公共·WM回调 | 稳定（不变） | 鼠标左键事件（内部重构路由，签名不变） |
| filemgr_on_rmouse | 公共·WM回调 | 稳定（不变） | 鼠标右键事件（内部扩展菜单项，签名不变） |
| filemgr_close_ctx | 公共·WM回调 | 稳定（不变） | 关闭右键菜单 |
| fm_layout_compute | 内部·新增 | 稳定 | 计算四区几何 |
| fm_sidebar_w | 内部·新增 | 稳定 | 响应式侧边栏宽度 |
| fm_sidebar_draw / fm_sidebar_hit | 内部·新增 | 稳定 | 侧边栏渲染/命中 |
| fm_toolbar_draw / fm_toolbar_hit | 内部·新增 | 稳定 | 工具栏渲染/命中 |
| fm_content_draw / fm_content_hit | 内部·新增 | 稳定 | 主内容区分发 |
| fm_listview_draw / fm_iconview_draw | 内部·新增 | 稳定 | 两种视图渲染 |
| fm_search_update / fm_search_filter | 内部·新增 | 稳定 | 搜索过滤 |
| fm_nav_enter / fm_nav_up / fm_nav_goto | 内部·重构 | 稳定 | 导航状态机（原 fm_enter/fm_up 重命名） |
| fm_op_rename / fm_op_delete / fm_op_newfile / fm_op_newdir / fm_op_paste | 内部·新增 | 稳定 | 文件操作 |
| fm_clip_set / fm_clip_clear | 内部·新增 | 稳定 | 剪贴板 |
| fm_ctxmenu_build / fm_ctxmenu_exec | 内部·重构 | 稳定 | 右键菜单（原 filemgr_ctx_exec 重构） |
| fm_statusbar_draw | 内部·新增 | 稳定 | 状态栏渲染 |

### 2.2.2 接口清单

#### 2.2.2.1 公共契约（filemgr.h —— 零变更）

以下六个函数签名与现有完全一致，**不修改 filemgr.h**：

```c
void filemgr_open(void);
void filemgr_draw(int x, int y, int w, int h);
int  filemgr_key(int k);
int  filemgr_on_mouse(int mx, int my, int ldown);
void filemgr_close_ctx(void);
int  filemgr_on_rmouse(int mx, int my);
```

**业务说明**：WM 按现有 app_t 回调表调用，行为契约不变。内部实现重构：filemgr_draw 内部委托给 fm_layout_compute → fm_toolbar_draw → fm_sidebar_draw → fm_content_draw → fm_statusbar_draw → 模态/菜单叠加层。

**前置条件**：theme_init 已由 WM 启动时调用；gfx 后台缓冲已就绪。

**后置条件**：绘制写入 gfx 后台缓冲；几何缓存 g_fm_list0/H/X/W 已更新供 on_mouse 使用。

**异常映射**：无异常返回（void/int=1 消费）。VFS 失败通过 g_fm_msg 状态栏提示。

#### 2.2.2.2 布局模块

```c
// 计算四区几何，结果写入静态布局缓存
static void fm_layout_compute(int x, int y, int w, int h);

// 响应式侧边栏宽度：w < FM_SIDEBAR_THRESHOLD 时返回 0
static int  fm_sidebar_w(int w);
```

**业务说明**：fm_layout_compute 在 filemgr_draw 入口调用，计算工具栏/侧边栏/主内容区/状态栏四区矩形坐标，缓存到静态变量供后续渲染与命中复用。fm_sidebar_w 实现响应式隐藏。

**前置条件**：theme_init 已调用。

**后置条件**：g_fm_x/y/w/h 及四区坐标缓存已更新。

**调用示例**：
```c
void filemgr_draw(int x, int y, int w, int h) {
    fm_layout_compute(x, y, w, int h);
    /* 主题令牌批量查询 */
    /* fm_toolbar_draw(); fm_sidebar_draw(); fm_content_draw(); fm_statusbar_draw(); */
}
```

#### 2.2.2.3 侧边栏模块

```c
// 渲染侧边栏：收藏位置分组 + 设备分组 + 当前位置高亮 + 磁盘容量
static void fm_sidebar_draw(int x, int y, int w, int h);

// 侧边栏命中判定：返回 1=消费，0=未命中
static int  fm_sidebar_hit(int mx, int my);
```

**业务说明**：fm_sidebar_draw 渲染两个分组——"收藏位置"（桌面/文档/下载/根目录）与"设备"（系统磁盘 + 容量标签）。当前目录匹配某入口时该入口以 COLOR_ACCENT_SOFT 高亮。fm_sidebar_hit 处理入口点击跳转。

**前置条件**：fm_layout_compute 已执行；侧边栏宽度 > 0（未隐藏）。

**后置条件**：点击入口则 g_fm_dir/stack/depth 更新并 fm_refresh；否则无状态变化。

**异常映射**：入口目录不存在 → set_msg("目录不存在")，不跳转。

#### 2.2.2.4 工具栏模块

```c
// 渲染工具栏：后退按钮 + 面包屑 + 视图切换 + 搜索框
static void fm_toolbar_draw(int x, int y, int w);

// 工具栏命中判定与事件路由
static int  fm_toolbar_hit(int mx, int my, int ldown);

// 面包屑布局预计算（处理超宽省略）
static void fm_crumb_layout(int x, int w_avail);
```

**业务说明**：工具栏从左至右四段。后退按钮在 g_fm_depth==0 时禁用态。面包屑按层级渲染，超宽时 fm_crumb_layout 标记中间层级为省略态，保留首尾可点击。视图切换按钮切换 g_fm_view（0↔1）。搜索框为 CTRL_TEXTBOX 控件，绑定 g_fm_search 缓冲。

**前置条件**：fm_layout_compute 已执行。

**后置条件**：g_crumb_x/g_crumb_w 已更新（含省略标记）；搜索框控件状态已更新。

**异常映射**：无。

#### 2.2.2.5 主内容区与视图模块

```c
// 主内容区分发：按 g_fm_view 调用列表或图标视图，处理空/无匹配提示
static void fm_content_draw(int x, int y, int w, int h);

// 主内容区命中判定
static int  fm_content_hit(int mx, int my, int ldown);

// 列表视图渲染
static void fm_listview_draw(int x, int y, int w, int h);

// 图标视图渲染（网格排列）
static void fm_iconview_draw(int x, int y, int w, int h);
```

**业务说明**：fm_content_draw 根据 g_fm_view 分发。当 g_fm_search 非空且 g_fm_visible 为空时显示"无匹配结果"；当目录为空时显示"文件夹为空"。列表视图复用现有行列渲染逻辑，选中行改用 COLOR_ACCENT_SOFT。图标视图按 FM_ICON_SIZE + FM_ICON_GAP 计算列数，逐项绘制 draw_icon_big + 名称标签（超长 ellipsis）。

**前置条件**：fm_layout_compute 已执行；g_fm_visible 已由 fm_search_filter 构建。

**后置条件**：选中/滚动状态可能更新。

#### 2.2.2.6 搜索过滤模块

```c
// 更新搜索关键字并触发过滤
static void fm_search_update(const char* keyword);

// 构建显示索引→真实索引映射表 g_fm_visible[]
static void fm_search_filter(void);

// 不区分大小写的子串包含匹配，返回 1=匹配
static int  fm_search_match(const char* name, const char* keyword);
```

**业务说明**：fm_search_update 在搜索框输入时调用，更新 g_fm_search 后调用 fm_search_filter。fm_search_filter 遍历 g_fm_names，对每项调用 fm_search_match，命中项的真实索引追加到 g_fm_visible[]。g_fm_search 为空时 g_fm_visible 为恒等映射。所有列表渲染/选中/操作经 g_fm_visible 间接寻址。

**前置条件**：g_fm_names/g_fm_n 已由 fm_refresh 填充。

**后置条件**：g_fm_visible[] 已更新；g_fm_sel/g_fm_top 归零。

**性能约束**：单次过滤遍历 ≤ 64 项（FS_MAX_FILES），满足 spec 4.1.3 的 80ms 延迟要求。

#### 2.2.2.7 导航状态机模块

```c
// 进入子目录（原 fm_enter 重命名）
static void fm_nav_enter(const char* name);

// 返回上级目录（原 fm_up 重命名）
static void fm_nav_up(void);

// 跳转到指定深度 K（面包屑点击）
static void fm_nav_goto(int depth);

// 跳转到指定目录 LBA（侧边栏入口）
static void fm_nav_goto_lba(uint32_t lba, const char* path_label);

// 刷新当前目录列表（原 fm_refresh 重命名）
static void fm_refresh(void);
```

**业务说明**：fm_nav_goto(depth) 回退祖先栈至指定深度（面包屑点击）。fm_nav_goto_lba 从根目录重新定位到指定 LBA（侧边栏收藏入口），重置祖先栈与路径名栈。两者均调用 fm_refresh。

**前置条件**：depth ∈ [0, g_fm_depth]；lba 为有效目录块。

**后置条件**：g_fm_dir/stack/path/depth 更新；g_fm_sel/g_fm_top 归零；g_fm_confirm/ctx 归零。

**异常映射**：depth 超上限 → 不操作；lba 无效(0) → 不操作；层级超 8 → set_msg("目录层级过深")。

#### 2.2.2.8 文件操作模块

```c
// 重命名当前选中项
static int  fm_op_rename(uint32_t dir, const char* old, const char* new_name);

// 删除当前选中项（文件或空文件夹）
static int  fm_op_delete(uint32_t dir, const char* name, int is_dir);

// 新建文件
static int  fm_op_newfile(uint32_t dir, const char* name);

// 新建文件夹
static int  fm_op_newdir(uint32_t dir, const char* name);

// 粘贴剪贴板内容到目标目录
static int  fm_op_paste(uint32_t target_dir);
```

**业务说明**：每个操作封装 VFS 调用 + 错误码映射 + set_msg 提示。返回 0=成功，<0=失败（错误码透传 VFS）。

**前置条件**：name 非空且合法（无路径分隔符）；dir 为有效目录 LBA。

**后置条件**：成功后 fm_refresh 刷新列表。

**异常映射**：
| VFS 返回 | 提示消息 |
|---------|---------|
| -1 (不存在/重名) | "文件不存在" / "名称已存在" |
| -2 (非空) | "文件夹非空" |
| -3 (目录满) | "目录已满" |
| -4 (数据区满) | "数据区满" |
| 其他 <0 | "操作失败" |

#### 2.2.2.9 剪贴板模块

```c
// 设置剪贴板源（复制或移动）
static void fm_clip_set(uint32_t src_dir, const char* src_name, int is_move);

// 清空剪贴板
static void fm_clip_clear(void);

// 查询剪贴板是否非空（决定"粘贴"菜单项是否可用）
static int  fm_clip_has_data(void);
```

**业务说明**：fm_clip_set 记录源目录 LBA、源文件名、操作类型。复制后保留剪贴板（可多次粘贴），移动后清空。

#### 2.2.2.10 右键菜单模块

```c
// 根据右键位置构建菜单项列表
static void fm_ctxmenu_build(int mx, int my);

// 渲染右键菜单
static void fm_ctxmenu_draw(void);

// 执行第 idx 项菜单动作
static void fm_ctxmenu_exec(int act);
```

**业务说明**：fm_ctxmenu_build 根据右键命中位置（文件/文件夹/../空白）构建菜单项，动作枚举扩展为：1=打开 2=改名 3=删除 4=新建文件 5=刷新 6=新建文件夹 7=上级 8=复制 9=移动 10=粘贴。空白处菜单在剪贴板非空时追加"粘贴"项。

**前置条件**：g_fm_ctx==1。

**后置条件**：执行动作后 g_fm_ctx=0（菜单关闭）。

---
## 2.3 数据模型

### 2.3.1 设计目标

数据模型需支持以下业务场景：
1. 单目录浏览（最多 64 项文件/文件夹）与两种视图模式渲染。
2. 多级目录导航（最多 8 级深度），祖先栈与路径名栈一致。
3. 搜索过滤状态下的间接寻址（显示索引 → 真实索引映射）。
4. 复制/移动剪贴板的跨目录源记录。
5. 模态输入（重命名/新建）与删除二次确认的临时状态。

**性能目标**：所有状态查询 O(1)；过滤构建 O(n)（n ≤ 64）；单次刷新 ≤ 64 次 VFS 调用，满足 spec 4.1.1 的 200ms 画面更新要求。

**容量目标**：目录项上限 64（FS_MAX_FILES）；层级上限 8；文件名上限 23 字节（FS_NAME_SZ-1）；搜索关键字上限 23 字节。

**兼容策略**：所有新增状态字段为静态全局变量追加，不改变现有字段顺序与含义；g_fm_names/size/type 数组保留原定义，新增 g_fm_visible 间接寻址层不破坏直接访问。

### 2.3.2 模型实现

#### 2.3.2.1 核心领域对象类图

```plantuml
@startuml
title 文件管理器核心数据模型

skinparam class {
    BackgroundColor #1e1e2e
    FontColor #ffffff
    BorderColor #4a9eff
    AttributeFontColor #cdd6f4
}

class FileItem {
    +name : char[24]
    +size : int
    +type : uint8_t
    +is_dir() : int
    +is_up() : int
}

class DirNavState {
    +dir_lba : uint32_t
    +stack : uint32_t[8]
    +path_names : char[8][24]
    +depth : int
    +enter(name) : void
    +up() : void
    +goto(depth) : void
    +refresh() : void
}

class ViewState {
    +view_mode : int
    +sel : int
    +top : int
    +visible : int[64]
    +visible_count : int
}

class SearchState {
    +keyword : char[24]
    +active : int
    +filter() : void
    +match(name, kw) : int
}

class OpState {
    +mode : int
    +op_kind : int
    +input : char[24]
    +confirm : int
    +del_idx : int
}

class ClipboardState {
    +src_dir : uint32_t
    +src_name : char[24]
    +is_move : int
    +has_data : int
}

class CtxMenuState {
    +open : int
    +x : int
    +y : int
    +items : int[12]
    +item_count : int
    +file_idx : int
}

class LayoutCache {
    +x, y, w, h : int
    +list_x, list_y, list_w, list_h : int
    +crumb_x : int[9]
    +crumb_w : int[9]
    +crumb_omit : int[9]
}

class SidebarEntry {
    +label : const char*
    +dir_lba : uint32_t
    +is_device : int
}

FileItem "1" -- "64" DirNavState : 当前目录项
DirNavState "1" -- "1" ViewState
DirNavState "1" -- "1" SearchState
SearchState "1" -- "1" ViewState : 过滤映射
DirNavState "1" -- "1" OpState
DirNavState "1" -- "1" ClipboardState
DirNavState "1" -- "1" CtxMenuState
DirNavState "1" -- "1" LayoutCache
SidebarEntry "1" -- "4..6" DirNavState : 收藏/设备入口

note right of ViewState
  visible[] 为显示索引→真实索引映射
  搜索非空时仅含匹配项
  搜索为空时 visible[i]=i (恒等)
end note

note right of CtxMenuState
  items 动作枚举扩至 12 容量
  (原 8 + 复制/移动/粘贴)
end note
@enduml
```

#### 2.3.2.2 对象关系与生命周期

| 对象 | 生命周期 | 创建/销毁策略 | 持久化 |
|------|---------|-------------|--------|
| FileItem (g_fm_names/size/type) | 会话级 | filemgr_open 初始化，fm_refresh 每次刷新 | 否（内存） |
| DirNavState | 会话级 | filemgr_open 重置为根目录 | 否 |
| ViewState | 会话级 | filemgr_open 重置；view_mode 会话内持久 | 否 |
| SearchState | 交互级 | 搜索框获焦时激活，清空时归零 | 否 |
| OpState | 交互级 | 操作发起时进入，Enter/Esc 退出 | 否 |
| ClipboardState | 会话级 | 复制/移动时设置，移动粘贴后清空 | 否 |
| CtxMenuState | 交互级 | 右键时打开，点击外/Esc/WM关时关闭 | 否 |
| LayoutCache | 每帧 | fm_layout_compute 每次 draw 更新 | 否 |
| SidebarEntry | 编译期 | 静态常量表 | 否 |

#### 2.3.2.3 持久化策略

文件管理器本身**不持久化任何 UI 状态**——视图模式、搜索关键字、选中项、导航栈均为会话内内存状态，关闭后丢失。所有文件数据持久化由 VFS 承载，本组件仅通过 VFS 接口读写，不绕过 VFS 直接访问存储（spec 4.4.3）。

侧边栏收藏位置入口表为编译期静态常量（桌面/文档/下载/根目录对应固定 LBA），不持久化用户自定义收藏。

#### 2.3.2.4 静态状态变量扩展清单

以下为在现有 filemgr.c 静态全局变量基础上**新增**的状态字段（现有字段保留不动）：

| 变量 | 类型 | 初始值 | 用途 |
|------|------|--------|------|
| g_fm_view | int | 0 (列表) | 视图模式 0=列表 1=图标 |
| g_fm_search | char[24] | "" | 搜索关键字 |
| g_fm_visible | int[64] | {0,1,2,...} | 显示索引→真实索引映射 |
| g_fm_visible_n | int | 0 | 过滤后可见项数 |
| g_fm_search_focused | int | 0 | 搜索框是否聚焦 |
| g_fm_clip_dir | uint32_t | 0 | 剪贴板源目录 LBA |
| g_fm_clip_name | char[24] | "" | 剪贴板源文件名 |
| g_fm_clip_is_move | int | 0 | 0=复制 1=移动 |
| g_fm_clip_valid | int | 0 | 剪贴板是否有数据 |
| g_fm_crumb_omit | int[9] | {0} | 面包屑各级省略标记 |
| g_fm_sidebar_entries | const SidebarEntry[] | {...} | 侧边栏入口表 |

现有需**扩容**的字段：
| 变量 | 现容量 | 新容量 | 原因 |
|------|--------|--------|------|
| g_fm_ctx_act | int[8] | int[12] | 新增复制/移动/粘贴动作 |

现有需**重命名**（语义不变，仅统一命名）：
| 原名 | 新名 | 说明 |
|------|------|------|
| fm_enter | fm_nav_enter | 模块前缀统一 |
| fm_up | fm_nav_up | 模块前缀统一 |
| filemgr_ctx_exec | fm_ctxmenu_exec | 模块前缀统一 |

---

## 2.4 关键技术决策与权衡

### 2.4.1 单文件改造 vs 拆分多文件

**决策**：在 `filemgr.c` 单文件内增量改造，不拆分为多文件。

**理由**：
- WM app_t 回调表按编译单元注册，拆分需修改 WM 注册逻辑，增加跨子系统耦合风险。
- 现有 filemgr.c 仅 356 行，新增约 400 行后约 750 行，单文件可控。
- FSOS 内核 -ffreestanding 环境下减少编译单元数降低链接复杂度。

**权衡**：牺牲单文件可读性换取编译集成简单性。通过静态函数 `fm_<模块>_<动作>` 前缀约定实现逻辑分模块。

### 2.4.2 搜索过滤的间接寻址 vs 原地过滤

**决策**：采用 `g_fm_visible[]` 间接寻址映射表，不原地重排 g_fm_names 数组。

**理由**：
- 原地重排破坏文件项原始顺序，退出搜索后需重新 fm_refresh（64 次 VFS 调用），违反 spec 4.1.3 的 80ms 延迟。
- 间接寻址仅内存操作（构建映射 O(64)），清空搜索时恢复恒等映射 O(1)，无 VFS 调用。
- 选中/操作经 g_fm_visible 间接寻址，统一了过滤与非过滤两种状态的访问路径。

**权衡**：所有列表访问需多一次间接寻址（g_fm_names[g_fm_visible[i]]），可忽略的常数开销。

### 2.4.3 图标视图网格列数计算策略

**决策**：列数 = `max(1, (content_w + gap) / (icon_size + gap))`，行数按列数推导，滚动以行为单位。

**理由**：
- 固定列数无法适应窗口缩放；动态列数随 content_w 变化，满足 spec 4.2.4 的自适应要求。
- 以行为单位滚动（而非以项为单位）简化选中→视区映射计算。

**权衡**：窗口宽度变化时列数跳变可能导致选中项位置突变，通过保持 g_fm_sel 不变（仅视区重算）缓解。

### 2.4.4 复制/移动的"先写后删"事务顺序

**决策**：移动采用"读源 → 写目标 → 删源"顺序，非"先删后写"。

**理由**：
- FSOS VFS 无事务/回滚原语。"先删后写"若写失败则数据永久丢失；"先写后删"若删失败仅产生副本（用户可手动清理）。
- 副本优于数据丢失，符合 spec 4.2.1 的"不得静默丢失操作"原则。

**权衡**：移动失败时可能残留副本，通过 set_msg 明确提示用户。

### 2.4.5 侧边栏收藏位置 LBA 的确定方式

**决策**：收藏位置（桌面/文档/下载）通过 `fs_subdir_lba(LBA_FS_DIR, name)` 在 filemgr_open 时一次性定位并缓存到 g_fm_sidebar_entries；若子目录不存在则该入口标记为禁用态。

**理由**：
- 避免每次侧边栏渲染都调用 VFS 定位（降低 draw 开销）。
- 子目录不存在时禁用入口符合 spec 5.2.3 异常场景处理。

**权衡**：若用户在会话中通过其他途径新建/删除了这些目录，侧边栏入口状态不会实时更新。可接受（会话内通常不重建系统目录），必要时 F5 刷新重新定位。

### 2.4.6 视觉常量去硬编码策略

**决策**：将所有视觉相关常量（工具栏高度、侧边栏宽度、状态栏高度、行高、图标尺寸、间距、圆角）替换为 theme_api 令牌查询；仅保留交互时序常量（双击 400ms）与容量常量（层级 8、菜单项 12）为硬编码。

**理由**：
- spec 4.4.1 / 5.15.1 明确禁止硬编码视觉常量。
- 交互时序与容量上限非视觉参数，不属主题令牌范畴。

**权衡**：令牌查询有函数调用开销，通过在 draw 入口批量查询并缓存到局部变量消除循环内重复调用。

### 2.4.7 公共 API 零变更的兼容性保障

**决策**：filemgr.h 的六个函数签名完全不变，所有新增能力通过内部静态状态与静态函数实现。

**理由**：
- spec 4.5.1 / 4.5.4 要求不破坏既有接口契约与子系统功能。
- WM app_t 回调表按函数指针注册，签名变更需同步修改 WM，扩大改造范围。

**保障措施**：
- filemgr_draw 签名不变，内部重构为委托 fm_layout_compute → 各模块 draw。
- filemgr_key 签名不变，内部新增 Ctrl+C/Ctrl+X/Ctrl+V 分支与搜索框输入分支。
- filemgr_on_mouse 签名不变，内部工具栏分支重构为 fm_toolbar_hit 四段路由。
- filemgr_on_rmouse 签名不变，内部菜单构建扩展复制/移动/粘贴项。
- filemgr_close_ctx / filemgr_open 签名与行为不变。

---

## 2.5 与现有 GUI 子系统集成方案

### 2.5.1 gfx 双缓冲集成

文件管理器所有绘制经 gfx 库写入后台缓冲，不直接调用 gfx_flip：

| 绘制需求 | 调用的 gfx 接口 | 说明 |
|---------|----------------|------|
| 面板/区域底色填充 | gfx_fill_idx / gfx_fill_rgb | 8bpp 用 idx，LFB 用 rgb |
| 圆角面板/选中行背景 | fill_round (现有静态包装) | 内部按 gfx_is_lfb 分发 AA/idx 路径 |
| 文字渲染 | cjk_ui_text / cjk_ui_text_ellipsis | 支持中文 16x16 + ASCII 8x8 |
| 图标渲染 | draw_icon_big (shell.h) | 文件夹 kind=10，文件 kind=6 |
| 半透明亚克力效果 | gfx_fill_round_rgb_alpha | LFB 路径，8bpp 降级为纯色 |

**上屏时机**：filemgr_draw 执行完毕后，由 WM 合成器统一调用 gfx_flip。本组件绝不自行 flip，避免与 WM 脏区合成冲突。

### 2.5.2 事件循环集成

WM 事件循环按以下顺序分发到文件管理器：

```plantuml
@startuml
title 事件分发顺序

start
:WM 接收硬件事件;
if (事件类型?) then (键盘)
  :filemgr_key(k);
elseif (鼠标左键) then (是)
  if (右键菜单打开?) then (是)
    :filemgr_on_mouse 优先判定菜单命中;
  else (否)
    :filemgr_on_mouse(mx, my, ldown);
  endif
elseif (鼠标右键) then (是)
  :filemgr_on_rmouse(mx, my);
endif
:WM 标记窗口脏区;
:WM 合成器调用 filemgr_draw;
:gfx_flip 上屏;
stop
@enduml
```

**事件消费约定**：filemgr_key/on_mouse/on_rmouse 始终返回 1（消费），防止按键/点击泄露到 WM 桌面层。模态输入模式（g_fm_mode==1）消费所有背景点击。

### 2.5.3 主题色集成

所有颜色经 theme_get_color_idx(COLOR_*) 查询，与 FSOS 桌面整体风格一致：

| 用途 | 令牌 | 色值基调 |
|------|------|---------|
| 面板/窗口底色 | COLOR_BG_PANEL | 深色 #1e1e2e |
| 标题栏/侧边栏底色 | COLOR_BG_TITLE | 深色略亮 |
| 主要文字 | COLOR_FG | 高对比浅色 |
| 次要/柔和文字 | COLOR_FG_SOFT | 中灰 |
| 选中/强调 | COLOR_ACCENT | 蓝色 #4a9eff |
| 选中行背景 | COLOR_ACCENT_SOFT | 柔和浅蓝 |
| 悬停背景 | COLOR_HOVER | 半透明高亮 |
| 输入框背景 | COLOR_FIELD | 深色凹槽 |
| 菜单背景 | COLOR_BG_MENU | 深色半透明 |
| 禁用态 | COLOR_DISABLED | 低对比灰 |
| 成功/警告/危险 | COLOR_SUCCESS/WARNING/DANGER | 状态色 |

**圆角**：窗口/面板用 RADIUS_PANEL（theme_get_radius(RADIUS_PANEL_T)），控件用 RADIUS_CTRL，菜单用 RADIUS_MENU_T。目标圆角范围 12-16px 由主题令牌配置，本组件不硬编码。

**间距**：控件内边距 GRID_SM，控件间距 GRID_MD，分组间距 GRID_LG，均经 theme_get_padding 查询。

### 2.5.4 control 控件库集成

工具栏搜索框与模态输入框复用 control.h 控件系统：

| 控件用途 | 控件类型 | 初始化方式 |
|---------|---------|-----------|
| 后退/视图切换按钮 | CTRL_BUTTON | control_init(&c, CTRL_BUTTON, id, x, y, w, h, label) |
| 搜索框 | CTRL_TEXTBOX | control_init + control_bind_text(&c, g_fm_search, 24) |
| 模态输入框 | CTRL_TEXTBOX | control_init + control_set_state(CTRL_STATE_FOCUSED) |
| 模态对话框背景 | CTRL_DIALOG | control_init(&c, CTRL_DIALOG, ...) |
| 右键菜单 | CTRL_CONTEXTMENU | 复用现有手动渲染（与 control 集成为后续优化） |

**焦点管理**：搜索框获焦时 g_fm_search_focused=1，键盘事件路由到 control_on_key(搜索框)；失焦时路由回文件管理器常规键处理。

---

## 2.6 兼容性方案

### 2.6.1 filemgr.h API 契约保障

| 公共函数 | 签名 | 行为变更 | 兼容性 |
|---------|------|---------|--------|
| filemgr_open | void(void) | 无变更（初始化新增状态字段） | 100% |
| filemgr_draw | void(int,int,int,int) | 签名不变，内部重构 | 100% |
| filemgr_key | int(int) | 签名不变，新增 Ctrl+C/X/V 与搜索输入分支 | 100%（新增分支不影响旧键） |
| filemgr_on_mouse | int(int,int,int) | 签名不变，工具栏路由重构 | 100% |
| filemgr_on_rmouse | int(int,int) | 签名不变，菜单项扩展 | 100% |
| filemgr_close_ctx | void(void) | 无变更 | 100% |

### 2.6.2 既有键盘快捷键保留

spec 4.5.2 要求保留的快捷键全部保留可用：

| 快捷键 | 现有行为 | 改造后 | 状态 |
|--------|---------|--------|------|
| 方向键 ↑↓ | 移动选中 | 不变 | 保留 |
| Enter | 打开/进入 | 不变 | 保留 |
| F2 | 重命名 | 不变 | 保留 |
| Del | 删除（二次确认） | 不变 | 保留 |
| Esc | 取消输入/菜单 | 不变 | 保留 |
| F5 / R | 刷新 | 不变 | 保留 |
| u / 退格 | 上级目录 | 不变 | 保留 |
| n / b | 新建文件/文件夹 | 不变 | 保留 |
| Ctrl+C / Ctrl+X / Ctrl+V | （原无） | 新增复制/移动/粘贴 | 新增（不冲突） |

### 2.6.3 既有右键菜单功能保留

spec 4.5.3 要求既有右键菜单保留，新增能力增量并入：

| 右键位置 | 现有菜单项 | 改造后 | 状态 |
|---------|-----------|--------|------|
| 文件上 | 打开/改名/删除/新建文件/刷新 | +复制/移动 | 增量 |
| 文件夹上 | 进入/改名/删除/新建文件夹/刷新 | +复制/移动 | 增量 |
| ".."上 | 进入上级 | 不变（禁止复制/移动/改名/删除） | 保留 |
| 空白处 | 上级/新建文件/新建文件夹/刷新 | +粘贴（剪贴板非空时） | 增量 |

### 2.6.4 不影响既有子系统

spec 4.5.4 要求改造不影响 Kernel/Boot/Filesystem/VFS/Terminal/Editor/GUI 等既有子系统：

| 子系统 | 影响面 | 保障措施 |
|--------|--------|---------|
| VFS (filesys) | 仅调用既有接口 | 不修改 filesys.h/.c，仅使用 fs_*_in 系列接口 |
| Editor | 仅调用 wm_launch_app(5) + editor_open_file_in | 不修改 editor.h/.c |
| WM | 仅按现有 app_t 回调契约交互 | 不修改 wm.h/.c，filemgr.h 签名零变更 |
| Theme | 仅调用 theme_get_* 查询接口 | 不修改 theme.h/.c/theme_api.h/.c |
| gfx | 仅调用既有绘制接口 | 不修改 gfx.h/.c |
| control | 仅调用 control_init/draw/on_key/on_mouse | 不修改 control.h/.c |
| Kernel/Boot/Filesystem | 无直接交互 | 不涉及 |

### 2.6.5 低分辨率自适应

spec 4.5.5 要求低分辨率下侧边栏自动隐藏：

- 窗口宽度 < FM_SIDEBAR_THRESHOLD (默认 480px) 时，fm_sidebar_w 返回 0，侧边栏不渲染，主内容区左边界贴合窗口左边界。
- 工具栏在极窄宽度下，搜索框宽度按比例压缩，面包屑区优先保证首尾节点可见。
- 状态栏文字超长时 ellipsis 截断，保证单行不越界。

---

## 2.7 验收映射

本设计覆盖 spec.md 第 5 章全部 15 项核心能力，映射关系如下：

| spec 核心能力 | 设计落点 | 覆盖状态 |
|--------------|---------|---------|
| 5.1 窗口整体布局 | 2.1.2 fm_layout + 2.6.5 响应式 | 已覆盖 |
| 5.2 侧边栏导航 | 2.1.2 fm_sidebar + 2.2.2.3 | 已覆盖 |
| 5.3 工具栏与面包屑 | 2.1.2 fm_toolbar + 2.2.2.4 + 2.1.3.2 | 已覆盖 |
| 5.4 列表视图 | 2.1.2 fm_listview + 2.2.2.5 | 已覆盖 |
| 5.5 图标视图 | 2.1.2 fm_iconview + 2.2.2.5 + 2.4.3 | 已覆盖 |
| 5.6 视图模式切换 | 2.1.2 g_fm_view + 2.2.2.4 | 已覆盖 |
| 5.7 搜索过滤 | 2.1.2 fm_search + 2.2.2.6 + 2.1.3.3 + 2.4.2 | 已覆盖 |
| 5.8 文件打开与目录进入 | 2.2.2.7 fm_nav_* | 已覆盖（复用存量） |
| 5.9 文件复制与移动 | 2.1.2 fm_clipboard + 2.2.2.8/9 + 2.1.3.4 + 2.4.4 | 已覆盖 |
| 5.10 文件重命名 | 2.2.2.8 fm_op_rename | 已覆盖（复用存量） |
| 5.11 文件删除 | 2.2.2.8 fm_op_delete | 已覆盖（复用存量） |
| 5.12 新建文件与文件夹 | 2.2.2.8 fm_op_newfile/newdir | 已覆盖（复用存量） |
| 5.13 右键上下文菜单 | 2.1.2 fm_ctxmenu + 2.2.2.10 + 2.6.3 | 已覆盖 |
| 5.14 状态栏与提示 | 2.1.2 fm_statusbar + 2.2.2.10 | 已覆盖 |
| 5.15 视觉风格一致性 | 2.5.3 主题色 + 2.4.6 去硬编码 + 2.5.1 双缓冲 | 已覆盖 |

spec 第 4 章 DFX 约束覆盖：

| DFX 约束 | 设计保障 |
|---------|---------|
| 4.1 性能（200ms 刷新/100ms 切换/80ms 过滤） | 2.4.2 间接寻址 O(64) + 2.5.1 双缓冲无闪烁 |
| 4.2 可靠性（失败提示/删除确认/状态自洽/自适应） | 2.2.2.8 异常映射 + 2.1.3.1 状态机 + 2.6.5 响应式 |
| 4.3 安全性（文件名校验/根目录保护/重名拒绝） | 2.2.2.8 前置条件 + VFS 错误码映射 |
| 4.4 可维护性（主题令牌/双缓冲/仅经VFS） | 2.4.6 + 2.5.1 + 2.6.4 |
| 4.5 兼容性（接口契约/快捷键/右键菜单/不影响他子系统/低分辨率） | 2.6 全节 |

---

> 本设计文档至此完成。后续由 spec-task-agent 据此分解为 tasks.md 编码任务。
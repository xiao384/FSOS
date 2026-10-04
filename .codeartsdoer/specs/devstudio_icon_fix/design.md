# 一、需求与存量功能关系分析

> 本设计面向 Feature `devstudio_icon_fix`，在既有 GUI 框架、语言运行时语义、用户鉴权语义之上做**缺陷修复与视觉收敛**。
> 需求来源：`.codeartsdoer/specs/devstudio_icon_fix/spec.md`（能力模块 5.1 代码运行入口与操作、5.2 Python 代码执行与结果呈现、5.3 应用图标视觉统一与美化）。
> 设计边界：不重写主题系统、窗口管理器、控件系统与 `app_t` 应用回调契约；不修改语言运行时执行语义；不触碰鉴权、密码掩码、会话重置、终端权限语义。

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 5.2 Python 源码执行链路（DevStudio → 运行时） | `run_file()` → `lang_launch("Python", src, name)` → `mp_fsos_run_str(src)` | `first/user/devstudio.c:243-260`；`first/user/lang.c:21-26`；`first/micropython/ports/fsos/mp_entry.c:197-216` | 75% |
| 5.2 程序输出采集与回填 IDE 输出面板 | `console_clear()`/`console_drain()` 环形缓冲 + `draw_output_lines()` 渲染 | `first/user/module.c:22-46`；`first/user/devstudio.c:250-257, 387-416` | 75% |
| 5.2 输出走图形界面（非全屏文本直写） | `mp_hal` 缓冲模式 stdout 经 `console_emit()` 进入环形缓冲 | `first/micropython/ports/fsos/mphalport.c:17-20, 204-208` | 75% |
| 5.2 运行状态反馈（成功/失败） | `g_run_rc` + 工具栏状态 chip + 状态栏文字 | `first/user/devstudio.c:440-444, 524` | 50% |
| 5.2 终端 Python 运行能力 | `cmd_python()` → `mp_fsos_run(MP_MODE_REPL)`；`terminal_run()` 对 `.py` 调 `lang_launch` | `first/user/terminal.c:287, 674-686` | 75% |
| 5.2 运行时可用性探测与终端回退 | `mp_available()` 分派 Better terminal 或内置 C 终端 | `first/mp_port/mp_entry.h:38-43`；`first/user/terminal.c:1216` | 75% |
| 5.1 键盘运行入口（列表/编辑两模式） | `devstudio_key()` 的 `Ctrl+R` 分支 | `first/user/devstudio.c:339-343, 353` | 100% |
| 5.1 运行前文件类型判定 | `lang_of()` 按扩展名大小写不敏感判定 | `first/user/devstudio.c:71-87, 244-245` | 50% |
| 5.3 磁盘图标加载与越界索引降级 | `icon_draw()` + `icon_sanitize()` | `first/user/icon.c:10-29` | 100% |
| 5.3 真彩图标程序化绘制（圆角/渐变光泽/AA） | `draw_icon_big()` / `tile_bg()` / `icon_rfill/rdisc/rline()` | `first/user/wm.c:325-504` | 75% |
| 5.3 图标模板令牌定义 | `ICN_GRID` / `ICN_RADIUS` / `ICN_CONTENT_PCT_MIN/MAX` | `first/user/theme.h`（图标模板段） | 50% |
| 5.3 桌面/开始菜单/Dock/文件管理器图标渲染 | `desktop_draw_icons()` / `startmenu` / `taskbar` / `filemgr` | `first/user/shell.c:135-152`；`first/user/startmenu.c:39`；`first/user/taskbar.c:121`；`first/user/filemgr.c:159-161` | 75% |
| 5.3 图标悬停/选中圆角高亮 | hover/selected 圆角半透明高亮 | `first/user/shell.c:140-145`；`first/user/taskbar.c:111-113` | 75% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 5.1.1 / 5.1.2 可见可点击运行入口 | 工具栏仅有状态 chip，运行仅靠状态栏文字提示 | 输入：无运行控件命中量；输出：无按钮语义与反馈 | 在 `devstudio.c` 工具栏引入可见运行控件与命中区域 |
| 5.1.2 鼠标运行入口 | `devstudio_on_mouse()` 仅处理侧栏与代码区 | 工具栏点击落空，无任何反馈 | `on_mouse` 增加工具栏命中分派 |
| 5.1.4 列表模式可运行 | 仅 `Ctrl+R` 隐式运行，界面无可见操作项 | 无鼠标可达路径 | 列表模式提供可点击运行操作项 |
| 5.1.5 运行入口状态正确 | 无禁用/不可用态概念 | 未选中文件、运行中点击无反馈 | 运行入口状态机 + 禁用视觉 |
| 5.1.6 类型校验前置提示 | `lang_of()` 失败仅写 `g_msg` 状态栏 | 未列出支持类型 | 提示文案含支持类型清单 |
| 5.1.7 语言入口可立即开工 | `devstudio_open_language()` 仅填 `g_new` 名与文字提示 | 需两次操作、无模板预览、不自动落盘 | 一键新建引导 + 可运行模板 |
| 5.2.1 运行能力真实可用 | 默认构建链接 `mp_stub.c`，`mp_available()==0` | 运行能力不在默认交付构建内 | 交付构建默认接入运行时，或明确降级 |
| 5.2.7 运行时不可用降级可读 | 桩实现 `vga_clear()` + `vga_draw_text()` + `kb_wait()` | 整屏文本直写、阻塞等待、不可恢复 | 图形化、非阻塞、可恢复的降级提示 |
| 5.2.2 无输出程序成功态 | `g_output_len==0` 与失败态不易区分 | 无专门空态语义 | 成功空输出显式空态提示 |
| 5.2.3 输出完整回填 | 输出面板仅在 `M_EDIT` 分支绘制 | 列表模式无输出承载区 | 列表模式运行后回填至输出区 |
| 5.3.1 模板统一 | `wm.c` 与 `icon.c` 两套图标实现并存 | 外廓、圆角、尺寸、底色规则不一致 | 收敛为单一模板渲染器 |
| 5.3.3 图形语义清晰 | `icon.c` 以 `>_`、`$_` 字符拼贴充当终端图形 | 小尺寸下不可辨识 | 内容图形语义化 |
| 5.3.5 / 5.3.6 配色协调与主题一致 | `icon_rgb_for_kind()` 真彩值硬编码散落在 `wm.c` | 绕过主题令牌 | 提炼统一图标色组 |
| 5.3.7 双路径观感协调 | 8bpp 退化为纯色；`icon_line()` 在 8bpp 仅落单个像素 | 8bpp 图形残缺、观感割裂 | 8bpp 过渡色混色绘制 |
| 5.3.10 标签对齐一致 | `shell.c` 以 `x+27-tw/2` 手工计算居中 | 排布规则未统一 | 统一图标—标签排布规则 |

### 1.1.3 需要新增的功能或接口

**A. 运行能力接入与降级（对应 5.2.1 / 5.2.7 / DFX 4.5.5）**

1. **交付构建默认接入运行时**
   - 输入：构建参数（默认 / `WithPython`）与内核侧 `mp_entry.h` 契约。
   - 输出：内核镜像链接真实运行时实现或桩实现。
   - 核心逻辑：使默认交付构建具备可执行 `.py` 的能力；若保留双构建，则交付镜像必须走含运行时路径。
   - 依赖：宿主侧构建链路（`first/CMakeLists.txt`、`first/build-mingw.ps1`、`tools/fsos.py --with-python`）。
2. **图形化运行时降级提示**
   - 输入：来源界面标识（DevStudio 输出面板 / 终端输出区）、不可用原因。
   - 输出：图形界面内的可读提示文本，界面保持可交互。
   - 核心逻辑：桩实现的 `mp_fsos_run*` 不再清屏直写，改为经 `console_emit()` 回填并由调用方输出面板呈现。
   - 依赖：`module.c` 的 console 缓冲接口、DevStudio 输出面板。

**B. 运行入口与运行会话（对应 5.1.1 ~ 5.1.8）**

1. **工具栏运行控件**：可见形态 + 鼠标命中 + 禁用态（无文件 / 类型不支持 / 运行中）。
2. **列表模式运行操作项**：对选中文件直接发起运行，入口可点击。
3. **运行会话状态机**：统一 `idle / validating / running / done / failed / unavailable` 六态，驱动入口可用性与状态反馈（`g_run_rc` 语义保持兼容）。
4. **语言入口一键新建引导**：语言入口进入且文件区为空时，提供一步创建当前语言可运行文件的引导，两次操作内得到可运行代码。

**C. 图标统一渲染（对应 5.3.1 ~ 5.3.11）**

1. **统一图标模板查询接口**：外廓形状、圆角半径、内容区占比、装饰层次，由主题令牌驱动。
2. **统一图标色组**：分类底色（语义色）定义，主题令牌驱动，同时提供真彩三元组与 8bpp 索引。
3. **统一图标渲染入口**：`icon_render_big(kind, x, y, size)`，内部按显示路径分派真彩 AA 与 8bpp 过渡色混色。
4. **内容图形语义表**：将 `icon.c` 的 6 种与 `wm.c` 的 19 种图标编号合并为**单一一套 kind 语义编号**，消除两套编号并存。
5. **8bpp 过渡色混色工具**：边缘像素以已登记过渡色模拟平滑，禁止硬边纯色堆叠。
6. **图标—标签统一排布规则**：桌面与应用网格中图标下方标签水平居中、间距统一。

## 1.2 存量功能详细分析

### 1.2.1 代码运行链路

**接口契约**

- `int lang_launch(const char* name, const char* src, const char* proc_name)`：惰性启动运行时并执行源码；返回 `0` 成功、负值失败。启动前后通过 `proc_add()/proc_kill()` 登记与释放程序进程（`lang.c:83-88`）。
- `int mp_fsos_run_str(const char* src)`：执行一段 Python 源码；返回 `0` 表示正常执行完毕（源码内异常由 MicroPython 自行打印）。真实实现见 `mp_entry.c:197`，占位实现见 `mp_port/mp_stub.c`。
- `int mp_available(void)`：本内核是否编译进真实运行时；真实实现返回 `1`，占位实现返回 `0`。
- `int mp_fsos_run(int mode)`：交互式入口（REPL / Better terminal），不返回直到用户退出。

**业务规则**

- 语言判定：`lang_of()` 取最后一个 `.` 后扩展名，逐字符小写化比较，识别 `.py` / `.c` / `.cc` / `.cpp` / `.java`（`devstudio.c:71-87`）。
- 输出采集：`console_clear()` 清空环形缓冲后调用运行时，再 `console_drain()` 一次性取出（`devstudio.c:250-257`）；`console_emit()` 同时镜像到串口（`module.c:28-33`）。

**扩展点**

- `lang_runtime_t` 运行时注册表（`lang.c:39-54`）：新增语言只需追加表项。
- 运行时 `run` 函数指针：执行侧唯一注入点。
- 输出通道：`console_emit/console_clear/console_drain` 三函数即输出侧契约，降级提示复用同一通道即可自动进入输出面板。

**约束（对设计的硬约束）**

1. **协作式时间预算仅覆盖可加载模块**：`module.c` 中 `sc_poll()` 以 10 秒为执行预算（`module.c:76-81, 161`），C/C++/Java 模块循环可检查 `poll`；**Python 侧无同等时间预算**，存在 `while(1)` 锁死风险，与 5.2.8 / DFX 4.2.1 冲突，属需补齐项。
2. **输出容量有限**：console 环形缓冲 16KB（`module.c:23`），DevStudio 输出缓冲 4096 字节（`devstudio.c:55`）。超长输出必须按可读规则保留最新内容（spec 5.2.3 异常场景 3）。
3. **运行是同步调用**：`run_file()` 内直调 `lang_launch()`，运行期间窗口主循环不重绘，与 DFX 4.1.1「界面冻结不超过 1 秒」存在存量约束；本设计以「发起即先呈现运行中状态 + 结束后立即恢复」满足可感知与可恢复要求，不引入多线程。
4. **桩实现不可恢复**：占位实现使用 `vga_clear()` + `vga_draw_text()` 直写帧缓冲并 `kb_wait()` 等待按键（`mp_stub.c`），破坏图形界面且阻塞，是 5.2.7 必须改造的对象。
5. **`g_run_rc` 语义被 UI 复用**：工具栏 chip 与状态栏均以 `g_run_rc == 0` 判成功（`devstudio.c:442-443, 524`），改造时须保持该语义与初值约定。

### 1.2.2 应用图标渲染链路

**接口契约**

- `void draw_icon_big(int kind, int x, int y, int size)`：`wm.c` 公开的图标绘制入口，被桌面、开始菜单、Dock、文件管理器共用（`shell.h:17`）。
- `void draw_icon(int kind, int x, int y)`：`draw_icon_big(kind, x, y, 26)` 的封装（`wm.c:506-508`）。
- `int icon_draw_auto(const char* name, int id, int x, int y)`：先尝试磁盘图标文件，失败回退程序化内嵌图标（`icon.c:134-137`）。
- `void icon_render(int kind, int x, int y)`：统一模板渲染声明，当前直接委托 `icon_draw_builtin()`（`icon.c:140-142`）。

**业务规则**

- `wm.c` 图标编号 `kind 0..18`：关于/用户/时钟/设置/终端/Python/C/C++/注销/开发/文件夹/磁盘/回收站/时钟/设置/关于/启动台/文档/Python。
- `icon.c` 图标编号 `ICON_* 0..5`：终端/用户管理/桌面/任务管理器/锁定/软件。
- **两套编号语义重叠且含义冲突**（例：`wm.c` 的 `kind 4` 为终端，`icon.c` 的 `ICON_TERMINAL` 为 `0`；`kind 1` 为"用户"而 `ICON_USERMGR` 为 `1` 但 `kind 1` 在 `wm.c` 中亦为用户，属巧合而非契约）。同一 `kind` 数值在两套实现下渲染出不同图形，是"风格孤岛"（spec I01/I03）的直接成因。
- 底色：`icon_bg_for_kind()` 返回调色板索引（`wm.c:273-296`）；`icon_rgb_for_kind()` 返回真彩三元组（`wm.c:299-322`）。二者**各维护一份 kind 映射**，且真彩值硬编码于界面文件，违反 DFX 4.4.1「图标单一来源」。

**扩展点**

- `draw_icon_big()` 内部的 `switch(kind)` 是图形扩展点。
- `tile_bg()` 是底色/装饰扩展点（真彩渐变光泽 vs 8bpp 纯色）。
- `icon_rfill/icon_rline/icon_rdisc` 是双路径绘制分派扩展点。

**约束**

1. **调色板索引上限**：`icon_sanitize()` 以 `COL_UI_DOCK_HI_SOFT`（`166..255` 视为未登记）为界降级为 `COL_DGRAY`（`icon.c:10-13`）。新增颜色必须登记在 `0..165` 区间内。
2. **双路径能力差异**：`gfx_is_lfb()` 真彩路径支持 AA 圆角、AA 圆盘、AA 直线、alpha 柔光；8bpp 路径仅有索引填充/描边。`icon_line()` 在 8bpp 分支只写端点像素（`wm.c:340, 351`），导致线条图形在 8bpp 下几乎不可见——这是双路径兼容（DFX 4.5.3）的**存量缺陷**。
3. **尺寸由调用方决定**：现有调用尺寸为 `54`（桌面）、`46`（开始菜单）、`42`（文件管理器）、`34`（Dock）、`26`（默认）、`32`（启动器网格，`ICON_SIZE`）。尺寸无令牌约束，圆角取 `size/5` 亦非令牌（`wm.c:361`），与 `ICN_RADIUS` 定义脱节。
4. **裁剪与脏区**：`draw_icon_big()` 首行做脏区相交判断后整图标跳过（`wm.c:360`）；`shell.c`/`taskbar.c` 的图标绘制未走裁剪包装，混用需谨慎。
5. **标签排布**：桌面标签以 `x + 27 - tw/2` 计算（图标 `size=54`，中心为 `x+27`），图标底 `y+54` 与标签基线 `y+66` 间距固定 12px（`shell.c:147-150`）；启动器网格标签以 `ix + (ICON_SIZE - lw)/2` 居中（`app.c:427-431`）。两处规则不同，间距未统一。

### 1.2.3 与前序规格的关系核实

- `gui_visual_align` 5.7 将编译器问题界定为"功能可用、呈现失败"；本次实机反馈表明在**默认交付构建**下运行功能本身不可用，因此本设计对 5.7 做修正性补充：以"构建接入 + 入口可见 + 降级可读"三条同时满足。
- `gui_visual_align` 5.8 与 `modern_ui` 5.1 已建立图标模板与双路径降级要求，但模板仅被 `wm.c` 部分采用、未被 `icon.c` 采用。本设计通过**单一渲染器 + 单一 kind 编号 + 令牌驱动**将模板落到位。
- 本设计不新增应用、不新增语言、不改变 `app_t` 回调契约与既有快捷键语义。
---

# 二、增量设计方案

## 2.1 实现模型

本特性由两条互不耦合的增量链路构成：**代码运行能力链**（5.1 / 5.2）与**应用图标视觉链**（5.3）。两条链路共享主题令牌与输出通道，但无相互依赖，可独立实现与验证。

总体策略：

1. **运行链**：不改变 `lang_launch → mp_fsos_run_str` 的既有调用契约，在**入口侧**补齐可见可点击控件与状态机，在**运行时适配侧**让桩实现改走 console 通道（图形化降级），在**交付侧**使默认构建接入真实运行时。
2. **图标链**：把 `wm.c` 的 `draw_icon_big()` 与 `icon.c` 的 `icon_draw_builtin()` 收敛为**单一渲染器 + 单一 kind 编号 + 令牌驱动色组**；`draw_icon_big()` 与 `icon_render()` 保留为兼容外壳并委托统一渲染器，从而不动 `app_t` 契约与任何调用点。

### 2.1.1 上下文视图

```plantuml
@startuml
left to right direction
skinparam componentStyle rectangle

actor "开发者用户 / 触屏用户" as User

package "FSOS 内核 (user 层)" {
  [DevStudio 运行入口\n(devstudio.c)] as IDE
  [终端 (terminal.c)] as TERM
  [运行编排 (lang.c)] as LANG
  [运行时适配\n(真实 mp_entry / 桩 mp_stub)] as MP
  [输出缓冲 (module.c)] as CON
  [统一图标渲染器\n(icon.c)] as ICON
  [图标模板与色组令牌\n(theme_api.h / icon.h)] as TOK
  [图标出入口\n(shell / startmenu / taskbar / filemgr / app)] as SURF
}

database "磁盘文件区\n(源码 / 图标文件)" as FS
rectangle "显示路径\n(LFB 真彩 / 8bpp 调色板)" as DISP
node "宿主构建链路\n(CMake / build-mingw.ps1 / fsos.py)" as BUILD

User --> IDE : 点击运行控件 / 运行快捷键
User --> TERM : python 命令
User --> SURF : 浏览桌面 / 开始菜单 / Dock
IDE --> LANG : lang_launch(源码)
TERM --> LANG : lang_launch(源码)
TERM --> MP : mp_fsos_run(REPL/BT)
LANG --> MP : mp_fsos_run_str(源码)
MP --> CON : console_emit(程序输出 / 降级提示)
CON --> IDE : console_drain -> 输出面板
CON --> TERM : console_drain -> 终端输出区
IDE --> FS : 读取源码
ICON --> FS : 读取图标文件(可选)
SURF --> ICON : icon_render_big(kind,size)
ICON --> TOK : 模板 / 色组 / 圆角 / 尺寸
ICON --> DISP : 真彩 AA 或 8bpp 过渡混色
BUILD --> MP : 是否链接真实运行时
@enduml
```

**通信方式与频率说明**：`SURF → ICON` 为每帧逐图标调用（桌面 4 个、开始菜单 13 个、Dock 至多 N 个），属高频路径，渲染器不得引入动态分配；`CON` 为运行期一次性读取；`BUILD → MP` 为构建期静态决策（链接期），运行期仅通过 `mp_available()` 读取结果。

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
skinparam componentStyle rectangle

package "运行链 (5.1 / 5.2)" {
  component "devstudio.c\n运行入口 UI + 运行会话状态机" as DS
  component "lang.c\n运行时注册与惰性编排" as LANG
  component "mp_entry.h\n运行时适配契约" as API
  component "mp_entry.c\n真实运行时" as REAL
  component "mp_stub.c\n降级适配(图形化提示)" as STUB
  component "module.c\nconsole 环形缓冲 + 可加载模块" as CON
}

package "图标链 (5.3)" {
  component "icon.c / icon.h\n统一模板 + 色组 + 渲染器" as ICON
  component "shell.c 桌面图标 + 标签排布" as SHELL
  component "startmenu.c / taskbar.c / filemgr.c" as OTHER
  component "app.c 启动器应用网格" as APP
  component "wm.c draw_icon_big (兼容外壳)" as WM
}

package "共享" {
  component "theme_api.h\n运行时设计令牌" as THEME
  component "gfx.c\ngfx_is_lfb / AA / 混色原语" as GFX
}

DS --> LANG
DS --> CON
LANG --> API
API ..> REAL : 链接其一
API ..> STUB : 链接其一
STUB --> CON
REAL --> CON
DS ..> THEME : 视觉令牌
SHELL --> WM
OTHER --> WM
APP --> ICON : icon_draw_auto
WM --> ICON : 委托统一渲染
ICON --> THEME
ICON --> GFX
@enduml
```

**模块职责**

| 组件 | 职责 | 增量变化 |
|------|------|---------|
| `devstudio.c` | DevStudio 三种模式（列表/编辑/新建名）的绘制、键盘、鼠标与运行会话 | 新增工具栏运行控件与命中、列表模式运行项、运行会话状态机、语言入口一键新建引导 |
| `lang.c` | 运行时注册表与惰性启动/释放 | 不改接口；仅在运行编排侧补充超时预算传递（如适用） |
| `mp_entry.h` | 运行时适配契约（`mp_available` / `mp_fsos_run*`） | **契约不变**，仅新增只读的不可用原因查询 |
| `mp_stub.c` | 未接入运行时时的降级适配 | 由整屏文本直写改为经 `console_emit` 的图形化降级提示（非阻塞、可恢复） |
| `module.c` | console 环形缓冲、可加载模块管理 | 复用既有三接口，不新增对外能力 |
| `icon.c / icon.h` | 统一图标模板、色组、渲染器 | 新增模板/色组查询与 `icon_render_big()`；合并两套 kind 编号 |
| `wm.c` | 既有 `draw_icon_big()` / `draw_icon()` | 改为兼容外壳，内部委托统一渲染器（保持签名与 `app_t` 契约不变） |
| `shell.c` | 桌面图标绘制与命中、标签排布 | 标签排布改走统一规则；图标绘制改走统一渲染器 |
| `startmenu.c` / `taskbar.c` / `filemgr.c` / `app.c` | 其余图标出入口 | 无接口变更，自动获得统一模板效果；`app.c` 由 `icon_draw_auto` 切换到统一渲染器 |

**配置项与取值策略**

- 图标尺寸：由调用点传入 `size`，模板统一按 `size` 推导圆角（`size * ICN_RADIUS / ICN_GRID`，下限 2px），替代现有 `size/5` 的硬编码比例。
- 内容区占比：由 `ICN_CONTENT_PCT_MIN/MAX`（50%–70%）约束，内容图形的包围盒必须落在有效内容区内。
- 运行超时预算：沿用 `module.c` 既有 10 秒预算语义，Python 侧对齐同一预算是可选加固项（不改变既有成功路径行为）。
- 运行时可用性：由构建期链接决策，运行期只读。

### 2.1.3 实现设计文档

#### （1）运行会话状态机

```plantuml
@startuml
[*] --> IDLE
IDLE --> VALIDATING : 点击运行控件 / Ctrl+R
VALIDATING --> IDLE : 无文件 / 类型不支持\n(入口提示 + 状态栏原因)
VALIDATING --> RUNNING : 校验通过\n(立即呈现"正在运行")
RUNNING --> DONE : 运行时返回 rc==0
RUNNING --> FAILED : 运行时返回 rc!=0
RUNNING --> UNAVAILABLE : mp_available()==0\n(降级提示, 界面可交互)
DONE --> IDLE : 输出回填完成 / 状态 chip 置成功
FAILED --> IDLE : 输出回填完成 / 状态 chip 置失败
UNAVAILABLE --> IDLE : 提示回填 / 界面恢复交互
IDLE --> RUNNING : 重复发起\n(串行: 直接拒绝并提示)
@enduml
```

**分支触发条件与处理策略**

| 状态迁移 | 触发条件 | 处理策略 | 对应用户感知 |
|---------|---------|---------|-------------|
| `IDLE → VALIDATING` | 点击运行控件或既有运行快捷键 | 两入口等价，进入同一校验路径 | 入口有按下反馈 |
| `VALIDATING → IDLE` | 无当前文件 / 扩展名不受支持 | 不进入运行态；在输出区给出原因与支持类型清单 `.py/.c/.cpp/.java` | 明确提示，入口呈禁用/提示态 |
| `VALIDATING → RUNNING` | 文件非空且类型受支持 | 先写"正在运行"状态并立即请求重绘，再同步调用运行时 | 500ms 内出现运行中反馈 |
| `RUNNING → DONE` | 运行时返回 `0` | 回填输出；输出为空时呈空态提示（区别于失败） | 成功状态 chip + 输出面板 |
| `RUNNING → FAILED` | 运行时返回非 `0` | 回填错误信息；状态 chip 置失败 | 明确失败原因 |
| `RUNNING → UNAVAILABLE` | `mp_available()==0` | 经 console 通道回填"当前构建未启用 Python 运行"及原因，绝不整屏直写、绝不阻塞等待 | 可读提示，桌面可继续操作 |
| `RUNNING → IDLE`（重复发起） | 上一会话未结束 | 拒绝并提示"正在运行"，避免状态错乱 | 无输出错乱 |

**兼容性**：状态机对外仍以 `g_run_rc`（`0` 成功 / 非 `0` 失败）与 `g_output_len` 表达结果，既有工具栏 chip 与状态栏逻辑（`devstudio.c:442-443, 524`）语义不变。

#### （2）运行入口交互流程（DevStudio）

```plantuml
@startuml
start
:界面绘制;
if (当前模式?) then (列表模式)
  :工具栏呈现"运行"控件\n(禁用态判定: 未选中文件);
  :列表项右侧呈现可点击运行项;
else (编辑模式)
  :工具栏呈现"运行"控件\n(禁用态判定: 未知类型 / 运行中);
endif
:用户点击运行控件;
if (控件处于可用态?) then (是)
  if (列表模式?) then (是)
    :打开选中文件(沿用既有 open_file);
  endif
  :进入 VALIDATING;
  if (类型受支持?) then (是)
    :进入 RUNNING;
    :lang_launch(源码);
    :console_drain 回填输出;
    :呈现成功/失败/不可用状态;
  else (否)
    :输出区提示原因与支持类型;
  endif
else (否)
  :给出明确禁用提示\n(禁止静默忽略);
endif
stop
@enduml
```

**鼠标命中设计**：工具栏已有固定布局（`title_h = 46`，`devstudio.c:420`），运行控件布置于工具栏右侧、状态 chip 左侧的独立命中矩形；`devstudio_on_mouse()` 在既有"侧栏 / 代码区"分派之前，先进行工具栏命中判定。清单模式与编辑模式共用同一命中矩形与同一触发函数，仅在禁用条件上不同。键盘 `Ctrl+R` 分支保持不变（`devstudio.c:339, 353`），仅改为复用同一触发函数，从而保证两入口行为严格等价（spec 5.1.3）。

#### （3）语言入口一键新建引导

```plantuml
@startuml
start
:从语言入口进入 DevStudio;
if (磁盘已有文件?) then (是)
  :呈现文件列表, 保持既有语义;
else (否)
  :在列表区呈现"新建当前语言文件"引导卡\n(含目标文件名与可运行模板预览);
  :提供可点击"创建并运行"入口;
  :一次点击 -> 创建文件(沿用 templ_for 模板) -> 直接进入 RUNNING;
endif
stop
@enduml
```

**要点**：既有 `devstudio_open_language()` 已按语言给出默认文件名（`main.py` / `main.c` / `Main.java`，`devstudio.c:199-201`）与 `templ_for()` 模板（`devstudio.c:90-97`），本设计仅将"提示文字"升级为"可点击的一步操作"，不引入新的模板内容、不改变新建文件语义（仍由用户显式触发）。

#### （4）统一图标渲染流程

```plantuml
@startuml
start
:icon_render_big(kind, x, y, size);
:查询模板 icon_template_get();\n推导圆角 r、内容区占比;
:查询色组 icon_palette_bg(kind);\n(8bpp 索引 + 真彩三元组);
if (gfx_is_lfb()?) then (真彩路径)
  :圆角底 + 顶部柔光渐变;
  :AA 内容图形(圆盘/圆角填充/AA 直线);
  :统一描边;
else (8bpp 路径)
  :圆角底(已登记索引);
  :内容图形以过渡色混色模拟边缘;
  :禁止硬边纯色堆叠 / 禁止未登记颜色;
endif
:返回, 由调用方自行绘制标签;
stop
@enduml
```

**分支说明**

- **内容图形完整性**：所有图形按 `size` 比例定位，包围盒受内容区占比约束；平滑与装饰不得缩小有效内容区或裁剪图形（spec 5.3.11）。
- **8bpp 混色策略**：对斜线/圆弧边缘，使用与底色同色相的已登记过渡色填充边缘像素；若所需色阶不可表达，退化为两层混色并保持风格提示（spec 5.3.3 异常场景 3）。修复要点是让 `icon_line` 在 8bpp 下按 Bresenham 逐像素绘制而非只落端点（当前 `wm.c:340, 351` 的结构性缺陷）。
- **磁盘图标与程序化图标同模板**：磁盘图标（`icon_draw`）沿用逐像素绘制但**外廓与底色由模板裁剪/着色**，保证与程序化图标风格一致；文件缺失/损坏/越界时按既有 `icon_sanitize()` 降级。
- **kind 统一编号**：以 `wm.c` 的 `0..18` 语义为准建立单一编号表，`icon.c` 原 `ICON_*` 通过静态映射表换算，**不改动 `icon.h` 既有宏名**（避免影响 `app.c` 等既有调用点），仅新增统一编号枚举供新代码使用。

#### （5）兼容性设计（红线对齐）

| 红线 | 保障方式 |
|------|---------|
| `app_t` 回调契约不变 | 不改 `wm.c` 应用表结构、不改注册/回调绑定；`draw_icon_big()` 签名与行为保持兼容 |
| 既有快捷键语义不变 | `Ctrl+N/S/R`、`Enter`、`Esc`、方向键分支逐条保留；仅新增"复用同一触发函数"的间接层 |
| 鉴权/密码掩码/会话重置/终端权限不变 | 本设计不触碰 `kernel/core/user.c`、`app.c` 登录流程、`terminal.c` 权限判定 |
| 双显示路径兼容 | 统一渲染器内部以 `gfx_is_lfb()` 分派；8bpp 补齐过渡色混色，两路径均提供完整图形 |
| 分辨率兼容 | 图形按 `size` 比例定位、按 `THEME_SF`/`gfx_font_scale()` 排布；标签排布按统一规则自适应，禁止重叠与越界 |

## 2.2 接口设计

### 2.2.1 总体设计

**接口分类**：分为（A）运行时适配接口、（B）DevStudio 运行入口接口、（C）统一图标渲染接口三类。其中（A）为**既有契约，保持稳定**；（B）以内部函数为主，不对外暴露版本化 API；（C）为本特性主要新增的对外能力，需按"图标单一来源"原则集中提供。

**变更策略**：所有既有公开函数签名、返回值语义保持不变（`mp_available`、`mp_fsos_run*`、`lang_launch`、`draw_icon_big`、`draw_icon`、`icon_draw_auto`、`icon_render`）。新增能力以**追加**方式进入 `icon.h` / `mp_entry.h`，不破坏既有调用点。

| 接口名 | 用途 | 所属模块 | 稳定性 |
|--------|------|---------|--------|
| `mp_available` | 查询本构建是否接入真实运行时 | `mp_entry.h` | 稳定（不变） |
| `mp_unavailable_reason` | 查询运行时不可用的可读原因 | `mp_entry.h` | 实验（新增） |
| `mp_fsos_run_str` | 执行 Python 源码 | `mp_entry.h` | 稳定（语义不变，桩实现行为修正） |
| `devstudio_run_current` | 由当前选择/编辑状态发起一次运行会话 | `devstudio.c` | 内部 |
| `devstudio_toolbar_hit` | 工具栏运行控件命中测试 | `devstudio.c` | 内部 |
| `icon_template_get` | 查询统一图标模板令牌 | `icon.h` | 稳定（新增） |
| `icon_palette_bg` | 查询某 kind 的 8bpp 底色索引 | `icon.h` | 稳定（新增） |
| `icon_palette_rgb` | 查询某 kind 的真彩三元组 | `icon.h` | 稳定（新增） |
| `icon_render_big` | 统一图标渲染（含双路径分派） | `icon.h` | 稳定（新增） |
| `icon_label_layout` | 图标—标签统一排布计算 | `icon.h` | 稳定（新增） |

### 2.2.2 接口清单

#### （A）运行时适配接口

```c
/* mp_entry.h —— 既有契约保持不变 */
int mp_available(void);
int mp_fsos_run_str(const char* src);
int mp_fsos_run(int mode);

/* 新增: 不可用原因查询（只读，占位实现返回可读原因，真实实现返回 NULL） */
const char* mp_unavailable_reason(void);
```

- **业务说明**：`mp_unavailable_reason` 用于让 DevStudio 输出面板与终端输出区给出"为什么不可用"的可读说明，替代桩实现的整屏文本。
- **前置条件**：无（任何构建下均可调用）。
- **后置条件**：无副作用，返回静态只读字符串指针；调用方不得释放。
- **异常映射**：不抛异常；真实运行时构建下返回 `NULL`，调用方回退到内置通用文案。
- **调用示例**：

```c
/* DevStudio 降级路径: 经 console 通道回填, 不直写帧缓冲 */
const char* why = mp_unavailable_reason();
console_clear();
console_emit('['); console_emit('p'); console_emit('y'); console_emit(']');
const char* msg = why ? why : "Runtime not built into this kernel.";
for (const char* p = msg; *p; ++p) console_emit(*p);
int n = console_drain(g_output, (int)sizeof(g_output) - 1);
g_output[n] = 0; g_output_len = n;
g_run_rc = -1;  /* 保持既有失败语义 */
```

#### （B）DevStudio 运行入口接口（内部）

```c
/* devstudio.c 内部: 单次运行会话的统一入口, 键盘与鼠标共用 */
static int  devstudio_run_current(void);
/* devstudio.c 内部: 工具栏运行控件命中测试; 返回 1 命中, 0 未命中 */
static int  devstudio_toolbar_hit(int mx, int my);
/* devstudio.c 内部: 运行入口当前是否可用（禁用态判定） */
static int  devstudio_run_enabled(void);
```

- **业务说明**：`devstudio_run_current` 承载状态机 `VALIDATING → RUNNING → DONE/FAILED/UNAVAILABLE`，是 `Ctrl+R`（列表/编辑）与工具栏点击的唯一实现体，从而保证两入口行为等价。
- **前置条件**：调用前界面布局参数（`g_dx/g_dy/g_dw/g_dh`、`g_mode`、`g_sel`、`g_cur`、`g_code_*`）已由 `devstudio_draw()` 更新。
- **后置条件**：`g_output` / `g_output_len` / `g_run_rc` 更新；界面保持可交互；不改变 `M_*` 模式的既有语义（列表模式运行会沿用既有 `open_file` 进入编辑模式）。
- **异常映射**：无文件 → 提示 `"请先新建或选择文件"`；类型不支持 → 提示 `"支持类型: .py / .c / .cpp / .java"`；运行中 → 提示 `"正在运行, 请稍候"`。
- **调用示例**：

```c
/* 工具栏点击分派（既有 on_mouse 前置判定） */
int devstudio_on_mouse(int mx, int my, int ldown) {
    if (!ldown) return 0;
    if (mx < g_dx || mx >= g_dx + g_dw || my < g_dy || my >= g_dy + g_dh) return 0;
    if (devstudio_toolbar_hit(mx, my)) { (void)devstudio_run_current(); return 1; }
    /* ... 既有侧栏 / 列表项 / 代码区分支保持不变 ... */
}
```

#### （C）统一图标渲染接口

```c
/* icon.h —— 模板令牌（只读快照） */
typedef struct {
    int grid;          /* 模板网格基准尺寸 (等价 ICN_GRID) */
    int radius;        /* 模板圆角半径 (等价 ICN_RADIUS) */
    int content_min;   /* 内容区占比下限 % */
    int content_max;   /* 内容区占比上限 % */
} icon_template_t;

/* 色组: 8bpp 索引 + 真彩三元组 */
typedef struct {
    uint8_t index;          /* 已登记调色板索引 (0..165) */
    uint8_t r, g, b;        /* 真彩三元组 (LFB 路径) */
} icon_color_t;

const icon_template_t* icon_template_get(void);
icon_color_t icon_palette_bg(int kind);
int  icon_render_big(int kind, int x, int y, int size);   /* 统一渲染, 返回 1 */

/* 图标—标签排布: 输出标签左上角 x 与基线 y */
typedef struct { int label_x; int label_y; } icon_label_pos_t;
icon_label_pos_t icon_label_layout(int icon_x, int icon_y, int size, int label_width);
```

- **业务说明**：`icon_render_big` 是全部图标出入口的统一渲染入口；`icon_palette_bg/rgb` 是图标底色的**单一来源**（替代现有 `icon_bg_for_kind` + `icon_rgb_for_kind` 双份映射）；`icon_label_layout` 统一桌面与网格的标签居中与间距规则。
- **前置条件**：`theme_init()` 已执行（令牌可用）；`x/y/size` 合理（`size ≥ 24`，否则按 `24` 处理）；调用点已按需做脏区裁剪。
- **后置条件**：在 `(x, y)-(x+size-1, y+size-1)` 范围内绘制完整图标；不修改任何全局状态；不分配堆内存（满足 DFX 4.1.3/4.1.4）。
- **异常映射**：`kind` 越界 → 使用默认图形（可辨识的占位圆），不崩溃、不越界绘制；8bpp 越界颜色 → 使用最近已登记色。
- **调用示例**：

```c
/* 桌面图标出入口: 统一渲染 + 统一标签排布 */
const icon_template_t* tpl = icon_template_get();
icon_render_big(g_icons[i].kind, x, y, 54);
int tw = cjk_ui_text_w(g_icons[i].label); if (tw > 100) tw = 100;
icon_label_pos_t lp = icon_label_layout(x, y, 54, tw);
txt_ellipsis_over(lp.label_x + 2, lp.label_y + 2, g_icons[i].label, 100, soft);
txt_ellipsis_over(lp.label_x, lp.label_y, g_icons[i].label, 100, fg);
(void)tpl;
```

- **兼容外壳**（不改变既有签名）：

```c
/* wm.c: 保持既有公开签名, 内部委托统一渲染器 */
void draw_icon_big(int kind, int x, int y, int size) { (void)icon_render_big(kind, x, y, size); }
void draw_icon(int kind, int x, int y) { (void)icon_render_big(kind, x, y, 26); }

/* icon.c: 保持既有公开签名 */
void icon_render(int kind, int x, int y) { (void)icon_render_big(kind, x, y, ICON_SIZE); }
```

## 2.3 数据模型

### 2.3.1 设计目标

本特性数据模型仅服务于两个目标：**表达一次运行会话的生命周期与结果**，以及**表达图标模板与图标项的领域概念**。

- **业务场景**：DevStudio 与终端发起运行并回填输出；桌面、启动器、Dock、开始菜单、标题栏渲染统一图标。
- **性能与容量**：运行会话为瞬态对象，同一时刻至多一个活动会话；图标模板与色组为**只读常驻**，不得随图标数量增长（DFX 4.1.4）；渲染过程零动态分配。
- **与存量数据兼容**：`g_output[4096]` / `g_run_rc` / `g_output_len` 等既有静态存储保留并作为运行结果的落地载体；图标磁盘文件格式（`ICN1` magic + `uint16` 宽高 + 索引像素）保持不变，不新增持久化结构（DFX 4.3.4）。
- **术语对齐**：与 spec 第 2 章（运行会话、运行入口、程序输出、输出区域、应用图标、图标模板、图标语义色、显示路径、降级呈现）严格一致。

### 2.3.2 模型实现

```plantuml
@startuml
class RunRequest {
  + target_name : string
  + source_text : string
  + language : Language
  + origin : Origin
  + validate() : bool
}

class RunResult {
  + status : RunStatus
  + output_text : string
  + error_text : string
  + origin : Origin
  + to_display() : string
}

class RunSession {
  - state : RunState
  + begin(req : RunRequest) : bool
  + finish(res : RunResult)
  + state_of() : RunState
  + enabled() : bool
}

enum Language {
  PYTHON
  C_CPP
  JAVA
  UNSUPPORTED
}

enum Origin {
  DEVSTUDIO
  TERMINAL
}

enum RunState {
  IDLE
  VALIDATING
  RUNNING
  DONE
  FAILED
  UNAVAILABLE
}

enum RunStatus {
  SUCCESS
  FAILURE
  TIMEOUT
  UNAVAILABLE
}

RunSession "1" o-- "0..1" RunRequest : 当前请求
RunSession "1" o-- "0..1" RunResult : 最近结果
RunRequest "1" --> "1" Language
RunRequest "1" --> "1" Origin
RunResult "1" --> "1" RunState
RunResult "1" --> "1" RunStatus

class IconTemplate {
  + grid : int
  + radius : int
  + content_min : int
  + content_max : int
  + decor_level : int
}

class IconColor {
  + index : uint8
  + r : uint8
  + g : uint8
  + b : uint8
}

class AppIcon {
  + kind : IconKind
  + size : int
  + source : IconSource
  + render(x : int, y : int) : void
}

class IconPalette {
  + bg_of(kind : IconKind) : IconColor
  + grouping() : ColorGroup
}

enum IconSource {
  BUILTIN
  DISK_FILE
}

enum IconKind {
  ABOUT
  USER
  CLOCK
  SETTINGS
  TERMINAL
  PYTHON
  C_CPP
  JAVA
  POWER
  DEVSTUDIO
  FOLDER
  DISK
  TRASH
  LAUNCHPAD
  DOCUMENT
  TASKMGR
  SOFTWARE
  LOCK
  DESKTOP
}

IconTemplate "1" --o "1..*" AppIcon : 约束外廓与内容区
IconPalette "1" --o "1..*" AppIcon : 提供底色
AppIcon "1" --> "1" IconKind
AppIcon "1" --> "1" IconSource
IconPalette "1" --> "1..*" IconColor
@enduml
```

**对象关系与生命周期**

- `RunSession` 为进程内单例（对应既有 `devstudio.c` 静态状态），生命周期与 DevStudio 窗口一致；`RunRequest` / `RunResult` 为每次运行的瞬态值对象，落地到既有 `g_buf` / `g_output` / `g_run_rc`，不引入堆分配。
- `IconTemplate` 与 `IconPalette` 为**只读单例**，由主题令牌派生，随主题切换重新派生（满足 spec 5.3.6「切换主题模式时图标颜色随主题协调变化」）。
- `AppIcon` 为**渲染期视图对象**（不常驻），每次渲染由 `kind + size + source` 现场构造，避免常驻内存（DFX 4.1.4）；`source` 区分磁盘文件与程序化生成，二者遵循同一模板（spec 6.3.5）。

**持久化策略**

- 运行数据：不持久化。输出仅存于 console 环形缓冲与 DevStudio 输出缓冲，运行结束即释放（DFX 4.2.2）。
- 图标数据：沿用既有 `ICN1` 磁盘格式（`icon.h` 已定义），仅在需要时经 `fs_read` 读取，用后即弃；不新增图标缓存与持久化结构。
- 禁止新增敏感持久化数据（DFX 4.3.4）。

**互斥约束提示**：`IconKind` 为**单一编号体系**，取代 `wm.c` 的 `kind 0..18` 与 `icon.c` 的 `ICON_* 0..5` 双轨；既有宏名保留为兼容别名（如 `ICON_TERMINAL` 映射到 `IconKind::TERMINAL`），既有调用点无需修改。
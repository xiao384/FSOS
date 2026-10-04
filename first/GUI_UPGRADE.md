# FSOS 桌面升级记录

> [!WARNING]
> **历史文档 —— 其完成度结论已被取代，请勿据此判断当前进度。**
> 本文是 2026-10-02 的历史实施记录，仅供追溯。正文「交付状态（2026-10-02）」一节
> 声称“十个阶段均已落地”，该结论**不再是当前状态**：`GUI_DESIGN_FOUNDATION.md`
> （2026-10-03，依据新一轮《修改.txt》）已改用 **17 阶段**口径，并在其开头与结尾
> 明确否定十阶段完成结论（“17 阶段尚未全部完成”）。
> **权威状态以 [`GUI_DESIGN_FOUNDATION.md`](GUI_DESIGN_FOUNDATION.md) 为准**；
> 本文正文按原样保留，不做改写。

> 本文保留 2026-10-02 的历史实施记录。最新《修改.txt》采用新的 17 阶段范围；当前审计、实际完成内容及未完成项见 `GUI_DESIGN_FOUNDATION.md`，历史阶段完成情况不代表新文档全部要求已实现。

原则：安全性与自由并存。保留现有账户密码格式及开发工具访问；通过边界检查、资源回收和可靠交互提升稳定性。

## Phase 1：架构核对（完成）

|职责|现有文件|发现|
|---|---|---|
|入口/应用分发|user/app.c、desktop.cpp、wm.c|共用 wm_demo_run；保留 app_t 回调|
|桌面|user/shell.c|壁纸缓存、图标、菜单已存在；小屏图标被隐藏|
|窗口|user/window.c、wm.c|已有焦点、层级、最小化/最大化；缺边缘缩放，按钮为旧交通灯|
|合成|user/compositor.c、kernel/drivers/gfx.c|已有脏矩形与裁剪；主循环过早清除重绘标记|
|输入|user/event_queue.c、kernel/drivers/kb.c、mouse.c|事件队列、组合键、滚轮；菜单未接键盘|
|字体|user/cjk.c、cjk_font.h|16/24 位图字库；UI 宽度与 ASCII 绘制不一致，省略号越界|
|主题/控件|user/theme.c、control.c、gui.c|令牌已有；部分控件仅画空框，点击回调缺失|
|应用|user/filemgr.c、editor.c、terminal.c、devstudio.c、taskmgr.c|保留文件与解释器逻辑，逐项迁移外观|
|构建|first/CMakeLists.txt、tools/fsos.py、kernel_build.py|Windows/MinGW 可验证，POSIX 宿主需要交叉工具链验证|

基线：完整镜像构建成功；109 项测试通过；256MB QEMU BIOS 启动、原生 ELF、Linux ELF、子进程等待通过。

## 实施与验收

按 Theme → Window Manager → Desktop → Taskbar → Start Menu → Animation → Controls → File Manager → Editor/Terminal/DevStudio 顺序，每阶段编译和回归后进入下一阶段。
跨平台指宿主工具及 QEMU 运行，不宣称能够直接运行任意 Windows/macOS 应用。未在本机运行的平台必须标为未实测。

## 交付状态（2026-10-02）

本轮完成统一桌面框架的基础版本，十个阶段均已落地。复用既有窗口、合成器、主题、事件队列和应用模块，没有创建第二套 GUI。Windows/MinGW 完整镜像和 QEMU 交互已验证；Linux/macOS 的工具链适配、安装生命周期和 CI 配置已实现，但本机无法替代这两个系统的实际构建验收。

|阶段|实现|验证|
|---|---|---|
|1 架构|上表核对现有模块与依赖|原有构建、测试、启动基线|
|2 Theme|深蓝主题、统一字号/间距/行高、16/24 像素 UI 字体|编译、字体测量与像素边界测试|
|3 Window Manager|右侧系统按钮、八方向缩放、工作区约束、焦点与层级|320/640/1920 宽度几何测试；QEMU 拖动/缩放/最小化/最大化/恢复/关闭|
|4 Desktop|保留壁纸和原创图标，小屏自动排列、统一菜单命中|编译和布局回归；真实桌面截图|
|5 Taskbar|居中开始/搜索/应用，运行标记、焦点高亮、时钟、最小化恢复|应用点击及恢复截图；现有任务栏测试|
|6 Start Menu|应用搜索、键盘导航、分页、会话最近文件、用户及电源|英文别名搜索、空结果、点击与小屏布局测试；QEMU 启动应用|
|7 Animation|100–250ms、固定池、带代次的句柄、最终帧重绘、可关闭|过期句柄/池容量/计时回绕/禁用完成状态测试|
|8 Controls|统一控件状态与数据绑定，点击/焦点/选择/文本编辑|真实 C 代码验证回调、取消点击、单选互斥、Shift+Tab、UTF-8 剪贴板|
|9 File Manager|响应式侧栏、工具栏、面包屑、文件列表、菜单、输入对话框|编译与回归；QEMU 浏览和窗口操作|
|10 Applications|Editor/Terminal/DevStudio 主题迁移；非阻塞任务管理器窗口、设置复选框|新建/保存/剪切/撤销、终端 help、各应用截图；完整镜像回归|

各阶段编译与测试日志保存在仓库根目录 `build/gui-phase*-build.log`、`build/gui-phase*-tests.log`；最终日志见下方。

## GUI 文件与职责

以下路径相对于 `first/`。表中同一行列出的头文件公开对应模块接口。

|文件|变更|
|---|---|
|`user/theme.c`、`user/theme_api.h`|颜色、字体、尺寸令牌；低成本默认效果；新增布局度量查询|
|`user/cjk.c`|统一 UI 测量与绘制，按完整 UTF-8 字符省略；编辑器固定 8/16 字符格，避免宿主显示缩放使光标失准|
|`kernel/drivers/gfx.c`、`gfx.h`|读取/恢复裁剪区；修复抗锯齿圆角右侧与底部镜像坐标错误|
|`kernel/drivers/kb.c`、`kb.h`|按键入队时保存修饰键，避免抬起 Alt/Win 后丢失组合键|
|`user/window.c`、`window.h`|系统按钮、边缘缩放、最大化与还原、工作区限制、焦点回退、客户区裁剪、动画完成动作|
|`user/wm.c`|接入新交互，正确向顶层窗口发送右键；修复开始菜单吞 Win 组合键；处理关闭动画、任务管理器、设置界面与重绘标记|
|`user/shell.c`、`shell.h`|桌面图标自动排列、绘制和命中共用几何；桌面菜单；保留壁纸缓存|
|`user/taskbar.c`、`taskbar.h`|居中布局、独立搜索入口、当前/运行状态、点击反馈、窗口恢复|
|`user/startmenu.c`、`startmenu.h`|搜索、方向键/Tab/Enter/Esc、分页、最近文件去重、注销与电源|
|`user/sidebar.c`|控制中心默认关闭，网络/蓝牙等未实现功能显示真实状态|
|`user/animation.c`|固定容量、非阻塞计时、句柄代次、关闭动画后完成待处理动作|
|`user/control.c`、`control.h`|五态绘制、完整点击周期、焦点链、控件数据绑定、列表/树/滚动条、共享剪贴板|
|`user/filemgr.c`|真实目录列表、工具栏、面包屑、对话框；输入对话框阻止点击背景；反馈创建/改名失败|
|`user/editor.c`|统一外观；文件缓冲扩展至文件系统上限；UTF-8 光标、选择/剪贴板/单步撤销；修复鼠标坐标及 INDEX.TXT 越界|
|`user/terminal.c`|主题化输出/提示符/状态区、视口滚动、500ms 光标刷新；粘贴不自动执行命令；退格与粘贴保留完整字符|
|`user/devstudio.c`|统一工具栏/代码区/输出区/状态区；响应式运行按钮与文件列表；复用已有运行入口|
|`user/taskmgr.c`、`taskmgr.h`|基于既有服务注册表的桌面窗口；显示实际已分配内存，不将旧的估算 CPU 数值当作测量结果|
|`user/module.c`、`module.h`、`mod_abi.h`|模块按实际大小映射并释放物理页，256MB 来宾也能运行；校验大小/入口/CRC，失败返回可见错误|
|`micropython/ports/fsos/mp_entry.c`、`mphalport.c`|Python 输出进入开发窗口，异常返回失败；避免缓冲模式重复串口输出|

其他内核、磁盘、模块、构建修复与此前工作保留在同一工作区，详见 `REPAIR_NOTES.md`。没有提交或重置用户已有修改。

## 新增与扩展 API

|接口|用途/约束|
|---|---|
|`theme_get_metric(metric)`|标题栏、任务栏、列表行高、图标、间距等统一度量；颜色/字体仍使用既有 Theme API|
|`gfx_get_clip(...)`|保存当前裁剪；应用绘制结束后恢复，避免破坏合成器的脏区域|
|`wm_constrain()`、`wm_resize()`、`wm_toggle_maximize()`|边界检查、八方向缩放、最大化/还原；缩放方向使用 `HT_RESIZE_*` 位组合|
|`wm_focus_top()`、`wm_window_anim_cancel()`|恢复顶层焦点，取消窗口上的旧动画|
|`startmenu_on_key()`、`startmenu_on_click()`、`startmenu_is_visible()`|统一菜单输入和打开/关闭动画可见性；返回动作码或 NONE/DISMISS|
|`startmenu_record_file(name, dir)`|记录会话最近文件，以目录和文件名去重|
|`taskbar_feedback(action)`|触发任务栏按压反馈|
|`control_bind_text()`、`control_bind_items()`|绑定调用者持有的缓冲区与条目数组，容量由调用者明确给出|
|`gui_clipboard_set()`、`gui_clipboard_get()`|进程内共享文本剪贴板；不连接宿主剪贴板|
|`taskmgr_open/draw/key/on_mouse/tick()`|任务管理器接入 `app_t` 回调，避免旧模态主循环阻塞桌面|
|`anim_*()`（兼容扩展）|签名保留；旧句柄不能再控制后来复用同一槽位的动画|

控件类型覆盖 Button、Label、TextBox、TextArea、CheckBox、RadioButton、ListBox、TreeView、Tab、ScrollBar、Menu、ContextMenu、Dialog、Panel；保留原有附加控件。控件支持五种状态，但复杂文本编辑和树模型仍有下述限制。

## 跨平台文件与使用

|文件|变更|
|---|---|
|`tools/host_platform.py`|宿主目录/工具发现；macOS/ARM 使用 x86_64 ELF 交叉编译器；Windows 直接传参，文件名不再交给命令解释器解析|
|`tools/env_report.py`|检查实际目标文件格式，避免误把 Mach-O/ARM 编译成功当作目标可用；提供正确安装提示|
|`tools/kernel_build.py`|所有编译/链接/汇编/剥离步骤共用探测工具；POSIX 静态非 PIE 链接；MicroPython 格式与工具一致；构建参数变化触发重建|
|`tools/patch_mod.py`、`artifact_check.py`|统一 32 字节模块头布局：保留 ABI/入口，正确回填并验证 size@16、CRC@20；CRC 覆盖头后有效负载|
|`tools/build_micropython.py`、`CMakeLists.txt`、`detect_host.cmake`、`toolchains/x86_64-elf.cmake`|IDE 和正式构建共用运行时，提供 ELF CMake 工具链入口|
|`micropython/ports/fsos/Makefile`、`mpconfigport.h`|禁用 red zone、统一 errno、补齐影响异常缓冲区布局的头文件依赖|
|`micropython/ports/fsos/setjmp.asm`、`setjmp.h`、`chkstk.asm`|区分 MS x64 与 SysV 参数/符号；保存 MS 非易失寄存器；使用指针宽度且足够大的异常缓冲区|
|`micropython/ports/fsos/libc/{stdio,stdlib,string,assert}.h`|裸机所需声明，复用已有内核堆和 MicroPython libc 实现，不依赖宿主的 C 库头文件|
|`tools/host_install.py`|用户目录安装/更新/运行/状态/回滚/卸载；原子切换镜像、保存用户区域、独占操作锁、路径约束|
|仓库根 `.github/workflows/ci.yml`|三平台测试/构建矩阵；macOS 安装 ELF 交叉工具链。此处配置已更新，未在本机声称远端 CI 已通过|

安装是每用户的便携安装：Windows `%LOCALAPPDATA%/FSOS`、macOS `~/Library/Application Support/FSOS`、Linux `$XDG_DATA_HOME/fsos`（默认 `~/.local/share/fsos`）。支持 `--prefix`。不写 Windows 注册表，不要求管理员，不绕过 macOS 沙盒；从普通终端启动所选 QEMU。宿主窗口外框由 QEMU/操作系统提供，虚拟机内部保持一致 FSOS 界面。

在仓库根目录执行：

```text
python first/tools/fsos.py checkenv
python first/tools/fsos.py build
python first/tools/host_install.py install --image first/output/image.img
python first/tools/host_install.py run
python first/tools/host_install.py update --image first/output/image.img
python first/tools/host_install.py status
python first/tools/host_install.py uninstall
```

安装目录内的 `fsos_host.py` 是独立启动器，例如 `python /path/to/FSOS/fsos_host.py run`；`--snapshot` 为不持久化的试运行。更新只接受相同磁盘布局，保留从用户区起至模块区前的全部数据。旧镜像保留一版，`rollback` 会恢复旧镜像及其**旧用户数据**。卸载默认留下 `user-data.img` 和布局信息；只有显式 `--purge-user-data` 才删除数据。工具只清理自身记录的文件，保留未知文件。异常退出可能留下 `.fsos-lock`；需确认没有运行中的 QEMU/更新后再手动移除，工具不会擅自抢锁。

Linux x86_64 需要 GCC/G++、binutils、make、NASM、Python 3 和 QEMU。macOS 使用 `brew install x86_64-elf-gcc nasm qemu`；该交叉编译器不带系统头文件，所以本次提供端口 libc 声明（[Homebrew 官方配方](https://raw.githubusercontent.com/Homebrew/homebrew-core/HEAD/Formula/x/x86_64-elf-gcc.rb)）。可用 `FSOS_CROSS_PREFIX` 或 `FSOS_CC/CXX/AR/NM/OBJCOPY` 覆盖工具路径。宿主可以是 ARM，当前来宾目标仍是 x86_64。实体机安装及 Windows/macOS 原生程序兼容不属于此安装器能力。

## 最终验证

- 125 项 unittest + 5 项现有函数式回归，共 **130 项通过**。unittest 日志：`build/final-tests.log`。
- 新增 `test_gui_framework.py`：实际编译运行 GUI C 代码，覆盖 UTF-8/绘制边界、圆角对称、窗口约束、菜单导航、动画句柄、控件交互和编辑器撤销。
- 新增 `test_host_install.py`：含中文/空格路径、完整数据区保留、更新失败不改变活动镜像、回滚、保留数据后重装、卸载保留未知文件、锁与路径逃逸拒绝。
- 新增 `test_setjmp_abi.py`：NASM 同时输出 ELF64/COFF64；实际执行本机 setjmp/longjmp 并检查缓冲区周围未被覆盖。
- 新增 `test_module_loader.py`：实际运行 C 加载器的坏头/CRC/读盘失败/部分分配清理路径，并用真实解释器执行 DevStudio 的 C/Java 默认模板。扩展模块产物测试，防止头部字段再次错位。
- 扩展 `test_host_platform.py`、GUI 字体/终端/界面回归用例；既有内存生命周期、模块磁盘布局和驱动边界用例继续通过。
- 正式完整 MicroPython 镜像构建成功，CMake 默认运行时构建成功。日志：`build/final-image-build.log`、`build/final-cmake-build.log`。
- 内核 2,840,368 字节，结束于 LBA 5558，低于用户区 LBA 6000；镜像逻辑大小 4GiB。
- QEMU 256MB 图形会话与 1024MB 启动/原生 ELF/Linux ELF 回归通过，没有记录到内核异常。GUI 操作截图：`build/gui-final-preview/`；运行日志：`build/final-runtime-1024.log`。
- `tools/verify_gui.py` 为可重复的快照键鼠脚本：开始菜单搜索启动、Win+E/Win+I、拖动、缩放、最大化/还原、最小化/任务栏恢复、Alt+Tab、编辑保存/剪切/撤销、终端和各应用。截图已经人工检查；脚本本身不是完整视觉断言系统。
- `tools/verify_runtime.py` 验证启动与用户程序哨兵；所有 QEMU 检查使用临时快照，不写入源镜像或真实用户数据。
- `tools/verify_languages.py` 在 256MB 来宾中创建并执行三种默认模板，检查 Python 输出、CINT_OK、JVM_OK；三者通过，开发窗口已显示结果。日志/截图：`build/gui-language-preview/`。同时修正了原模板中现有子集解释器不支持的语法。

复现：

```text
python -B -m unittest discover -s first/tools/tests
python first/tools/verify_gui.py first/output/image.img --output build/gui-final-preview
python first/tools/verify_runtime.py first/output/image.img --memory 1024
python first/tools/verify_languages.py first/output/image.img
cmake --build build/repair-cmake -j 4
```

## 已知边界与下一步

1. Linux/macOS 的真实构建、安装和图形交互，UEFI 与实体硬件仍需对应环境验收；目前的三平台单元测试包含平台模拟，不能替代这些验收。
2. 使用内嵌中文位图字库，常用界面中文已检查；缺失码点仍显示占位框，不宣称覆盖全部 Unicode。高分辨率几何与字体已做本机逻辑测试，尚无多显示器、热插拔或完整 DPI 设置。
3. TextArea/TreeView/Dialog 是可复用基础控件，尚无通用多级撤销、复杂选区、无限树模型和自动布局。TreeView 展开状态限前 32 项；编辑器提供单步撤销。DevStudio 的原有编辑容量/快捷键能力仍少于 Editor。
4. 开始菜单搜索应用；最近文件是会话记录，不是全盘索引。终端显示一个真实会话，不宣称支持多个终端会话。
5. 网络、音量设备尚无完整后端，任务栏/控制中心不会伪造已连接状态。任务管理器当前展示旧服务注册表，不等同于完整调度器进程监视器。
6. 文件系统仍有既有格式限制：文本文件与带长度头的二进制文件未用独立类型区分，部分二进制文件大小显示不准确；下一步应增加向后兼容的类型/长度元数据。
7. 保留脏区域与部分重绘，关闭默认模糊；没有加入每帧忙等动画。未做实体设备帧率/功耗基准；编译仍有既有与部分紧凑代码的警告，不宣称零警告或性能已达生产指标。
8. 下一步优先跑三平台 CI 和 UEFI，补齐文件类型/长度元数据，再扩展 DevStudio 编辑能力、异步解释器执行、通用控件选区/撤销及性能采样。

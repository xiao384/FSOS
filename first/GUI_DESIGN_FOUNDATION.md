# FSOS Design System：架构审计与基础阶段

日期：2026-10-03。依据用户本轮明确授权的《修改.txt》，按其第 44 节先完成架构审计与可验证的主题基础，再修复阻塞它们的字体和重绘问题。本记录对应新文档的 17 阶段，不沿用历史报告的十阶段完成结论。

## Phase 1 — Architecture Analysis

状态：完成本轮架构核对与实施计划。

|职责|真实实现位置（相对 first/）|审计结论|
|---|---|---|
|启动与显示模式|boot/loader.asm、boot/uefi/main.c、kernel/core/kernel.c|BIOS 使用 VBE；UEFI 使用 GOP。现有分辨率保存和重启切换属于 BIOS 路径，不能据此声称 UEFI 已验收。|
|像素与双缓冲|kernel/drivers/gfx.c、vga.c|UI 使用 160 起始的颜色索引；过去绘图层固定色表与运行时 Theme 脱节，导致模式切换不真正改变像素。本轮修复。|
|入口与窗口|user/app.c、wm.c、window.c、win_snap.c|已有应用回调、焦点、拖动、缩放和最小化/最大化；继续复用。吸附/最大化连续转换的恢复几何仍需专项修复，完整全屏状态待实现。|
|合成|user/compositor.c、surface_cache.c|已有脏区域、合并和裁剪；本轮修复合并升为全屏后漏绘，以及绘制回调中新脏区域被清除。Surface Cache 尚未成为实际窗口离屏绘制路径。|
|输入|kernel/drivers/kb.c、mouse.c、user/event_queue.c|已有键鼠、组合键和事件队列。保留输入协议，外观页补齐键盘与鼠标操作。|
|字体|user/cjk.c、cjk_font.h、font.c、glyph_cache.c|16/24 像素位图；原 font 测量使用旧固定尺寸，绘制使用 UI 尺寸。本轮统一，并严格处理错误 UTF-8；字形缓存仍未接入光栅化。|
|主题与控件|user/theme.c、theme_api.h、theme.h、control.c|已有颜色、圆角、间距、尺寸、动画令牌。本轮接通真实色板并增加主题版本、强调色和选中背景上的文字色。|
|桌面与入口|user/shell.c、taskbar.c、startmenu.c|已有桌面、壁纸缓存、Dock、搜索菜单和会话最近文件；复用 startmenu。独立 launcher.c 尚不是实际桌面入口，不另建第二套菜单。|
|应用|user/filemgr.c、editor.c、terminal.c、devstudio.c、taskmgr.c、settings.c|保留文件、编辑、解释器等原逻辑；本轮主要增强设置与主题联动。|
|平台与宿主工具|platform/platform.c、tools/host_platform.py、host_install.py|Python 宿主适配已有实现；C 平台层仍有占位接口，不能视作 Windows/macOS/Linux 三套原生后端。|
|更新与卸载|user/updater.c、uninstaller.c|下载、校验及部分安装/卸载接口仍存在占位返回值；后续必须接入真实后端与失败处理，不能作为更新成功依据。|
|构建与验证|CMakeLists.txt、tools/fsos.py、kernel_build.py、verify_gui.py|Windows 本机完整镜像、CMake 和 QEMU 可验证；Linux/macOS、UEFI、实体硬件不能由本机测试代替。|

实施顺序：先打通 Theme → Graphics，再增加设置持久化；修复字体测量与重绘基础缺陷；编译、单元回归、QEMU 像素与重启测试；随后进入完整字体/窗口状态阶段。

本阶段未替换 GUI 架构，也未修改密码存储方式。

## Phase 2 — Theme Foundation 及相关基础修复

状态：本轮基础交付完成。已实现可切换的深浅主题、四种强调色、外观持久化、低成本透明效果控制和主题变化后的全局重绘。完整设计系统仍需后续 DPI、字体缓存、应用细节迁移等工作。

### Modified Files

以下为本轮实际修改；部分文件在本轮开始时已存在但尚未被 Git 跟踪，不能视为本轮从零新增。

|文件|Changes|
|---|---|
|kernel/drivers/gfx.c、gfx.h|新增 UI 色板发布接口，只影响 UI 颜色命名空间；保留传统 VGA 和图片颜色索引。|
|user/theme.c、theme_api.h|把运行时主题发布到绘图层；四种强调色；增加 COLOR_ON_ACCENT；主题版本号驱动重绘；默认透明纯色而非高级模糊；工作区底部预留 Dock 实际高度。|
|kernel/core/sysconf.c、sysconf.h|在旧配置保留区增加版本、模式、强调色、效果四字节；验证输入，写盘失败恢复内存配置旧值；保持 512 字节配置与显示字段偏移。|
|user/settings.c、settings.h|外观页五项设置：主题、强调色、桌面动画、降低动画、透明效果；支持点击、上下键及 Enter/空格；立即应用并保存，明确显示保存失败；启动恢复偏好。|
|user/wm.c|动画初始化后加载外观偏好；主循环响应合成器脏标记，确保切换主题触发整屏更新。|
|user/shell.c、taskbar.c、window.c|顶部栏、Dock、窗口标题栏使用统一表面透明度；关闭透明效果时使用不透明表面；Dock 启动标识改为代码绘制的 FSOS F 字形。|
|user/compositor.c、compositor.h|修复脏矩形合并升为全屏后漏绘；保留绘制期间的新失效区域；主题变化清理缓存并全屏重绘；帧率只统计实际绘制，空闲不会自动改变用户的效果设置。|
|user/cjk.c、cjk.h|严格校验 UTF-8，拒绝过长编码、代理区、超范围码点；截断序列安全降级；空字符串指针安全处理；暴露字形可用性查询。|
|user/font.c、font.h|测量与绘制使用同一 UI 字体尺寸；新增行高、字形尺寸、缺字标志、回退查询；更正缓存尚未接入的注释。|
|tools/tests/test_gui_framework.py|C 测试构建器支持关闭模拟 gfx，使测试能够链接真实绘图层。|
|tools/tests/test_display_settings.py|扩展外观偏好保存/加载、非法值、保存失败用例。|
|tools/verify_display.py|测试坐标适配 Dock 工作区预留高度。|
|GUI_UPGRADE.md|标记为历史记录，指向本轮 17 阶段状态，避免混淆。|

### Added Files

|文件|用途|
|---|---|
|tools/tests/test_design_foundation.py|三个实际 C 代码集成测试：主题到真实 RGB、字体/错误 UTF-8/边界、合成器重绘与空闲行为。|
|tools/verify_design_foundation.py|通过 QEMU 键鼠操作设置页，断言实际像素、重启后的主题与磁盘偏好，并保存截图。|
|GUI_DESIGN_FOUNDATION.md|本次架构、交付、测试、边界及后续阶段记录。|

### New APIs

- `gfx_set_ui_palette(colors, count)`：发布 UI RGB 表；拷贝并限制颜色值，不保留外部指针。
- `theme_get_accent_choice()` / `theme_set_accent_choice(choice)`：查询与设置四种强调色。
- `theme_get_revision()`：主题外观版本，供合成器检测失效。
- `theme_get_surface_alpha()`：透明效果关闭时返回 256，否则返回 220。
- `sysconf_save_ui(mode, accent, effects)`：验证并保存外观偏好，失败返回 -1。
- `settings_apply_preferences()`：初始化后加载有效外观配置。
- `cjk_has_glyph(cp)`：查询当前内嵌字库是否提供字形。
- `font_get_line_height()` / `font_get_glyph_metrics(cp, out)` / `font_fallback(cp)`：与现有 UI 绘制一致的字体度量与缺字回退查询。
- `compositor_get_fps()`：查询最近采样周期实际合成帧率；空闲为 0，不能用作硬件性能承诺。

### Compatibility

- 旧 Theme、CJK、窗口与应用接口保留；新增 COLOR_ON_ACCENT 位于原颜色令牌末尾，原索引不变。
- 配置仍占一个扇区。分辨率字段仍在偏移 26/28/30；外观字段使用偏移 32–35，带 0xA1 标记及范围验证。旧配置没有有效外观字段时使用默认值。
- 写盘失败时本次外观仍可在当前会话使用，界面提示“已应用，保存失败”；不把失败显示成保存成功。
- 8bpp 保留既有调色板降级；四种强调色的真彩显示属于 LFB 路径，8bpp 不保证呈现四种不同强调色。
- 安全与自由偏好沿用用户要求；账户密码格式未改动，未加入密码哈希。
- 分辨率仍通过“设置 → 显示器”保存，BIOS 重启后生效；本轮不宣称支持热切换。

### Build Result / Boot Result / GUI Test / Regression

日志与截图路径相对仓库根目录。

|项目|结果与证据|
|---|---|
|完整镜像构建|PASS，`build/design-final-build.log`；内核 2,910,864 字节，结束于 LBA 5696，低于数据区起点 6000；镜像逻辑大小 4 GiB。|
|CMake 构建|PASS，`build/design-cmake.log`；仍有既有警告，不宣称零警告。|
|unittest|PASS，130 项，`build/design-final-tests.log`。|
|窗口关闭等函数式回归|PASS，5 项，`build/design-close-tests.log`；与 unittest 合计 135 项。|
|BIOS 启动与外观|PASS，`build/design-runtime.log`；QEMU 256 MB，深色面板 RGB(25,35,50)、浅色面板 RGB(255,255,255)、紫色选中背景 RGB(111,66,168) 均与实际像素匹配。|
|外观持久化|PASS，设置页操作后重启；主题与强调色恢复，启动读取的四字节配置为 A1 01 01 02，对应浅色、紫色、动画关闭、降低动画开启、透明关闭。|
|窗口与布局|人工检查 `build/design-preview/appearance-dark.png`、`appearance-restored.png`、`settings-maximized.png`；设置项可读，最大化窗口位于顶部栏与 Dock 之间。|
|分辨率回归|PASS，`build/design-display-runtime.log`；800×600、1024×768、1280×720、1920×1080 保存并重启生效；鼠标恢复 640×480、小屏翻页、两次确认系统重启均通过。截图位于 `build/design-display-preview/`。|

QEMU 使用临时快照；外观测试另建临时镜像，不把测试偏好写入源镜像。当前检查范围内未发现功能回归。原生/Linux ELF、语言运行器本轮未重跑，不引用旧日志作为本轮通过证据。

复现命令：

```text
python -B first/tools/fsos.py build
cmake --build build/repair-cmake -j 4
python -B -m unittest discover -s first/tools/tests
python -B first/tools/verify_design_foundation.py first/output/image.img --output build/design-preview
python -B first/tools/verify_display.py first/output/image.img --output build/design-display-preview
```

### Known Issues

1. 字体仍使用内嵌位图，并非完整 Unicode。Glyph Cache 尚未接入绘制；尚无用户可选的 1.25/1.5/2 倍 UI/字体缩放，当前是按屏幕尺寸选用 16/24 像素字体。
2. 窗口吸附与最大化共享恢复几何，连续状态转换需要下一阶段专项修复；完整全屏、跨分辨率统一恢复状态尚未完成。
3. 部分应用装饰仍使用旧颜色或尺寸，浅色主题与各强调色的全应用对比度验收尚未覆盖；本轮验证了主题色板、设置页及桌面基本布局。
4. 高级模糊、窗口离屏缓存和背景快照未完成；本轮只交付可控的低成本透明表面。空闲帧率不再自动启用模糊。
5. 独立 launcher、通用确认对话框、C 平台层和更新/卸载仍有未接入或占位实现，不能把它们的返回值当作真实操作成功。后续接入前需要修复失败语义与确认流程。
6. Windows 本机、BIOS QEMU 已验证；macOS/Linux 宿主、UEFI 与实体设备未实测。网络、音量、多终端、文件元数据等原有边界未在本轮补齐。

### Completion / Next Step

|新文档阶段|当前状态|
|---|---|
|1 Architecture Analysis|本轮审计完成。|
|2 Theme / Design Tokens|本轮可运行基础完成；完整 DPI 与全应用细节验收待补。|
|3 Font / Text|测量一致性/UTF-8/字形度量回退已补；字形缓存已接入并支持 48px，用户可配置缩放 1×~2× 已交付（2026-11-22）。基线字体验收待做。|
|4 Window Manager|修正 Dock 工作区预留；普通/吸附/最大化/全屏统一状态机与转换测试已完成（2026-11-22）。|
|5 Compositor|修复基础重绘缺陷；离屏表面与缓存管线待做。|
|6 Desktop Shell|沿用原实现；表面透明度已接入，其他新要求待补。|
|7 Dock / Taskbar|沿用原实现；原创 F 标识与透明度已接入，完整行为验收待补。|
|8 Launcher / Search|沿用 startmenu；新文档要求未全部验收。|
|9 Animation|已有动画系统；本轮接入持久化开关与降低动画。|
|10 Controls|已有基础控件；新文档完整能力未验收。|
|11 File Manager|沿用原实现；新文档完整能力未验收。|
|12 Editor|沿用原实现；新文档完整能力未验收。|
|13 Terminal|沿用原实现；多会话等要求待做。|
|14 DevStudio / Task Manager / Settings|本轮完成外观设置；其他扩展待做。|
|15 Platform Abstraction Layer|存在基础接口，原生后端未完成。|
|16 Host Compatibility|已有宿主工具与 CI 配置；三平台实际验收未完成。|
|17 Installer / Updater / Uninstaller|宿主工具已有部分生命周期实现；原生占位后端待补，不能视为阶段完成。|

整体状态：新文档基础阶段已交付，17 阶段尚未全部完成；不以文件数量估算虚假的总完成百分比。

**已完成（2026-11-22）**：
- 统一窗口普通/吸附/最大化/全屏恢复状态：独立 `geom_state` 状态机 + `ox..oh`(snap) / `rx..rh`(max/full) 分离恢复槽，F11 全屏快捷键，9 项状态转换测试（`test_window_geom_state.py`）。
- 字体缓存与用户可配置缩放：字形缓存上限提升至 48px（支持 2× 缩放仍命中缓存，大尺寸优先用 24px 源字形）；UI 缩放 1×/1.25×/1.5×/2× 经 `sysconf.ui_scale` 持久化，设置→外观第 6 项切换，字体与全部像素 metric 同步缩放，5 项新测试（`test_ui_scale.py`）。

**P0/P1 基础核心（2026-12-02）**：
- P1 原生 ELF 多段封装已完成：`build_userland.py` 生成 RX(5)+RW(6) 双段 ELF（按 section flags 找首个可写段作 4KB 对齐分界），`elf.c` 两遍加载（先 RW 拷贝，再对只读段收敛为可执行不可写），**W^X 已打开**（`wx_init(1)`，串口 `[sec] wx=on nxe=1 wp=1`）。这是后续打开 W^X 与跑通 OpenSSH 的共同前置。
- P0 内核地基中 `SYS_NET` 经核实已有完整 uaccess 校验；W^X 依赖的多段前置已消除。

**P2 Linux 程序支持（2026-12-04 进展）**：loader 搜索路径补 `/lib64` + `/usr/lib64`；`R_X86_64_COPY(5)` 已实现；`wait4` 改为真正阻塞。**真实 OpenSSH 资产已落地**：`tools/fetch_openssh.py` 从 Debian bookworm 下载 openssh-client 9.2p1 + 核心依赖（19 个 ELF，9.7MB），SONAME 规范化后写入 `assets/openssh/manifest.json`；`kernel_build.py` 合并 Chrome+OpenSSH 清单到一次 FSCH 注入；`ssh -V` 入口已接 `linux_execve_argv("/usr/bin/ssh")`。**W^X 下 Linux ELF 修复**：两遍映射（先 RW|NX 拷贝，可执行段收敛为 RX），栈/BRK/共享表面补 NX；BusyBox 全命令实测通过。**2026-12-04 定位**：`ssh -V` 的 `rc=-5` 根因不是 loader，而是 `tools/runtime_probe.py:fixture()` 把测试镜像截断为 16MiB（32768 扇区），ssh blob 在 LBA 52932 超出 → `ata_read_sectors` 越界拒绝；已改为动态扩展镜像覆盖全部 FSCH 资产。内核链接与 PT_INTERP 解释器改为互斥（避免二次重定位）。`linux_elf_parse` 失败分支加串口诊断（`[elf] reject:` / `[execve] elf parse rc=-N`）。**2026-12-05 P2 深入**：修复内核 ld 两个结构性 BUG：① 库映射固定 1MB 步进 → libcrypto 4.7MB 会被后续库覆盖，改为按 `obj->size` 页对齐推进；② `linux_ld_load_deps_blob` 重复映射已映射到 `LINUX_BASE` 的 root（返回 -EISDIR），新增 `linux_ld_load_deps_at(root, root_base)` 只加载 DT_NEEDED。实测 ssh 已能完成段映射 + 依赖加载并跳到用户态（`iret rip=0x28065FAB`），但因 glibc TLS/符号版本初始化不完整在用户态 #PF（cr2=0xFFFFFFFFE000008A）。**PT_TLS 已实现（2026-12-05）**：`linux_elf_info_t` / `linux_ld_dep_t` 保存 PT_TLS 完整信息（p_vaddr/p_align/p_filesz/p_memsz/p_offset），新增 `linux_ld_tls_span()`/`linux_ld_init_tls()` 实现 x86-64 variant I 布局（TCB 16B + 对齐 TLS 块 + fs:0 自引用），execve 分配用户页建 TLS 并设 fs_base（`case 59` 与 `linux_execve_argv` 两路径）。实测 ssh 不再 #PF（此前 cr2=0xFFFFFFFFE000008A 的用户态崩溃消除）。新增 `test_linux_tls.py`（布局/对齐/拷贝/TCB 自引用）。**重定位补全（2026-12-06）**：`R_X86_64_TPOFF32(18)` 与 `R_X86_64_IRELATIVE(37)` 已实现；发现并修复关键 BUG——**root 主程序自身的 `.rela.plt` 从未被重定位**（PLT 跳到链接期 stub `0x100xxx` 导致 #PF），把 root 作为 dep[0] 登记进 `linux_ld_load_deps_at` 一并重定位；TLS 布局改为 glibc x86-64 正确约定（TCB 在 TLS 区末尾、fs 指向 TCB、变量用 fs 负偏移）；重定位拆为两阶段（加载→TLS 布局→重定位），新增 `linux_ld_relocate_loaded()`。实测 ssh 不再 #PF，进程正常跳到用户态。`test_linux_tls.py` 覆盖布局/对齐/TCB。**仍未完成**：`GLIBC_2.36` 符号版本匹配、glibc 运行时语义（atexit/stdio 初始化）；2026-12-06 进一步诊断确认：ssh 进程创建后**既不调用 exit、也不触发 futex WAIT、也无 #PF**，静默停住——阻塞点已收敛到调度层/glibc 初始化交互，需单步跟踪用户态指令定位；`ssh -V` 验收标记为 deferred，不伪装成功。

**execve 上下文页表修复（2026-12-07）**：内核内 ring3 syscall 跟踪定位到关键 BUG——BusyBox shell 的 `execve("/usr/bin/ssh")` 从用户 syscall 上下文发起时（当前 CR3 是调用方用户页表），原 `paging_clone_kernel()` 克隆了整个当前地址空间，新空间继承 shell 已占用的 `0x400000+` 库映射，导致 DT_NEEDED 库（libc.so.6）映射到同基址时失败；新增 `paging_clone_kernel_space()`（克隆当前页表但跳过所有用户叶子，仅保留内核映射，用户中间表留空壳按需填充），`linux_image_build_blob_ex` 改用该 API。修复后实测 execve 完成、ssh 进程 glibc 初始化走完 `arch_prctl/set_tid_address/brk/mmap/rt_sigaction/writev/exit_group`，不再静默停住；之前"进程静默停住"的结论系仅探测 exit(60) 未探测 exit_group(231) 所致的误判。剩余：libc 逐页装载耗时不稳定（25s 等待偶有不足）与 ATA 偶发读到非 ELF magic，`ssh -V` 验收继续标记 deferred，不伪装成功。

**ATA/VM 稳定性修复（2026-12-07 续）**：ring3 syscall 跟踪与 ATA 扇区实测确认 `execve("/usr/bin/ssh")` 偶发 `[elf] reject: magic` 是 ATA 时序问题——`ata_read_sectors`/`ata_write_sectors` 在 `ata_select` 后未等待 >=400ns 就写命令寄存器，LBA 锁存偶发失败读错扇区；补 4 次 `inb(ATA_ALT)` 延迟。另发现诊断清理时曾误删 ATA 读取的 `ata_wait` 错误检查，导致 QEMU 崩溃，已恢复。`LINUX_BLOB_WIN_SECS` 16→64（8KB→32KB 批量读，减少 ATA 命令数）；`verify_gui.py` QEMU 内存 256→512MB（256MB 下 PMM 可用帧仅剩 7MB，512MB 下 54MB）。修复后 verify 全流程 PASS、无异常；`ssh -V` 仍因 execve 加载 libc 阶段输出不稳定标记 deferred，不伪装成功。

**控制面板 macOS 化 + 分辨率免重启切换（2026-12-08）**：① 设置窗口按 macOS 系统设置观感重做视觉——侧边栏独立底色 (`COLOR_BG_MENU`) + 1px 分隔线，内容区圆角卡片，窗口在大屏上限为基准画布 1.5 倍（960×621，`ui_layout.c` 无硬编码分辨率阈值，640×480 冻结快照不变）；② 桌面新增"设置"图标（双击打开），开始菜单入口保留；③ 默认分辨率改为 1920×1080——`loader.asm` 在无 sysconf 保存偏好时把 1920×1080 候选交换到首位（`[disp] req=1920x1080 act=1920x1080 src=default`）；④ **免重启切换分辨率**：新增 `gfx_set_mode_runtime()`（Bochs VBE 0x1CE/0x1CF 端口，QEMU std VGA 生效；GOP/UEFI 路径返回不支持），`gfx_mode_runtime_switchable()` 从桩变为真实探测；设置显示器页"应用"按钮先保存偏好再立即切换，成功后 `wm_relayout()` 重排窗口 + 整屏重绘，失败才回退"重启后生效"。实测 1920×1080 ↔ 1280×768 双向切换正常、桌面与窗口重排无花屏。

**下一阶段**：P2 剩余（内核 ld 符号版本 + ssh 动态链接闭环）；P3 终端 PTY/交互输入；P4 SSH。GUI 侧剩余：窗口离屏缓存与背景快照、高级模糊（阶段 5）；完整 DPI 验收（阶段 2）；三平台 CI 与 UEFI 实测（阶段 16）。

## 后续修复：窗口按钮缺少图标

用户反馈应用左上角关闭、最大化、最小化按钮没有可识别的 UI。检查确认原实现只画红/黄/绿背景，未画功能符号。

- `user/window.c`：从左到右常显关闭 ×、最小化 —、最大化 □；最大化后显示两个重叠方框表示还原。非焦点窗口同样显示符号，不依赖悬停。
- 绘制坐标改为跟随当前动画帧，避免标题栏与按钮横向错位；命中矩形与实际按钮边界一致，按钮上方或下方仍可拖动标题栏。
- `user/theme.c`、`theme_api.h`、`kernel/drivers/gfx.c`、`gfx.h`：追加 `COLOR_ON_STATUS`，为红/黄/绿底上的符号提供深色前景；原有颜色索引不变。8bpp 使用黑色降级。
- `user/window.h`：修正按钮顺序注释，实际顺序为关闭、最小化、最大化/还原。
- 新增 `tools/verify_window_controls.py`，通过真实 QEMU 像素和鼠标操作检查 640×480 与 1920×1080 下的深浅主题和四种窗口动作。
- 新增 `tools/tests/test_window_controls.py`，验证常显符号、普通/最大化图标、聚焦/失焦、8bpp/LFB、两个字体尺寸、命中边界和动画坐标。

完整镜像构建 PASS（`build/window-controls-build.log`）。133 项单元测试 PASS（`build/window-controls-tests.log`）。QEMU 两种分辨率下的深浅主题符号和关闭、最小化、最大化、还原全部 PASS（`build/window-controls-runtime.log`）；截图位于 `build/window-controls-preview/`。

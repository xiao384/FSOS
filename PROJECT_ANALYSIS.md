# FSOS 项目分析报告（历史基线快照）

> ## 状态：只读历史文档，不是待办清单，也不是当前缺陷清单
>
> **本报告记录的是 2026-11-01 静态审阅时的问题基线**。第七节的 P0/P1/P2 是**当时的建议**，
> 其中多项已被后续工作覆盖（见下方时效对照），**不要直接照此执行**。
>
> 文档角色与权威顺序（从新到旧）：
> 1. **当前事实**：根目录 [`README.md`](README.md) 第五节（含 2026-11-22 实测结果）、
>    `first/README.md`、`first/*_20261115.md` 系列文档；
> 2. **修复记录**：[`FIXES.md`](FIXES.md)（针对本基线的改动，其"未编译未测试"声明已被
>    2026-11-22 实测覆盖）；
> 3. **本文件**：历史根因与影响范围，仅供追溯。
>
> ### 第七节建议的时效性（2026-11-22 核对）
>
> - **已解决**：P0-3 `pack --vmdk` 静默失败（已产出 VMDK）；P0-4 用户指针校验
>   （11-15 已加 `uaccess_write_ok` 等）；P0-6 沙盒开关接入构建（FIXES.md B5-B8）；
>   P0-13 `requirements.txt`（已存在）；P0-16 文档重写（根 README 已重写）。
> - **部分解决 / 仍需推进**：P0-1 ISO 宏名（FIXES.md B2 已改，但 ISO 引导仍未实测）；
>   P0-5 真实 PMM（11-15 有改进，但 e820 位图仍是目标）；P2-18 版本控制（已有 git，
>   但大量改动未提交）。
> - **仍有效**：P0-2 显示偏好 LBA、P0-7 CMake 白名单、P1 各项、P2 卫生项。
>
> ⚠️ 本文件的静态分析结论未经当时环境实测；任何"当前状态"判断请以第 1 类文档为准。

> 分析对象：`E:\project\clion\project_system`
> 分析方式：静态源码/文档审阅（`read` / `glob` / `grep`）+ 已入库的启动日志与截图
>
> **重要说明**：本次分析期间 `pwsh` 工具在本环境中持续无法启动
> （`STATUS_DLL_INIT_FAILED`，退出码 3221225794），因此**未能实际执行构建、测试或运行验证**。
> 所有结论均来自静态阅读；标注为"推断"的结论建议实机复核。
> 另注：本环境的 `grep`（ripgrep）**跳过隐藏目录**，故 `.codeartsdoer/`、`.codebuddy/`、
> `.github/` 等内容需用 `glob` / `read` 单独获取（报告中相关结论已单独核实）。

---

## 一、摘要

**FSOS（自由安全操作系统 / Freedom Security OS）是一个从零编写的 x86-64 裸机操作系统**：
自研引导链、抢占式调度器、ring3 用户态与 `syscall/sysret`、VFS 与磁盘文件系统、
UEFI GOP 图形栈、窗口管理器与完整桌面应用族，并内嵌 MicroPython 1.22 运行时、
自制 C / JVM 子集解释器与 Linux ELF 兼容层（Linuxulator）。

项目**规模与工程化程度远超其自身 README 的描述**：约 1.5 万行内核 C、
约 1.5 万行用户态 C、约 1.4 万行构建工具 Python、2,382 行汇编；
配有统一构建驱动、产物校验、三平台 CI 矩阵、31 个真实单元测试与 13 份规格文档
（共 40 份 spec / design / tasks / architecture_analysis 文档）。

但这次分析发现了一个贯穿全项目的模式——**大量"已实现"的功能实际上未接线**：

- 沙盒安全子系统（7 个文件、约 850 行）不仅 `sandbox_init()` 从未被调用，
  其"测试执行"环节更是把**软件包的路径字符串当作字节码**喂给虚拟机；
- `updater_verify()` 无条件返回成功（签名校验永远通过）；
- 内核的"原生分辨率 + 抗锯齿文字"路径中 `g_scale` 恒为 1，
  整套抗锯齿字形函数是**不可达的死代码**；
- `python` 命令是空操作，可用的交互 REPL 无任何调用方；
- 13 份规格中 12 份的任务清单勾选率为 0%（仅 `cross_platform` 有勾选）。

再叠加**已确认为真实**的构建缺陷（ISO 引导加载器只读 1 个扇区内核、
`pack --vmdk` 静默空操作、分辨率偏好从错误的 LBA 读取），
"文档声称已验证"与代码实际行为的落差是本项目当前最需要正视的问题。

| 维度 | 评价 |
|------|------|
| 工程化 / 构建体系 | ★★★★☆ 统一驱动 + 产物校验 + CI + 真实单测 |
| 内核功能广度 | ★★★★★ 调度/分页/ELF/VFS/网络/蓝牙/图形/多语言运行时 |
| 内核正确性 | ★★☆☆☆ 多处真实缺陷，分页与堆存在问题 |
| 安全隔离 | ★☆☆☆☆ 无物理内存管理、无用户指针校验、GUI 在 ring0 |
| 构建/打包可靠性 | ★★☆☆☆ ISO 与 vmdk 路径存在确认缺陷 |
| 文档一致性 | ★★☆☆☆ README 严重过期，多份文档互相矛盾 |
| 工作区卫生 | ★★☆☆☆ 构建产物入库、约 45 个临时脚本、整树备份 |

---

## 二、项目规模

| 部分 | 行数/数量 | 说明 |
|------|------|------|
| `first/kernel/**/*.c` | **9,577** 行 | 内核核心 + 驱动（含 1,085 行 Linuxulator） |
| `first/user/*.c` | **14,820** 行 | 用户态/GUI/应用/沙盒（最大的一块） |
| `first/tools/*.py` | **14,308** 行 | 构建与验证工具链（**超过内核 C 代码**） |
| `first/**/*.asm` | **2,382** 行 | 引导扇区、IDT、syscall 入口、MicroPython 垫片 |
| `first/user/` | 107 个文件（49 个 C/C++ 编译单元） | GUI 应用与子系统 |
| `first/tools/tests/` | 31–32 个测试文件 | 真实 C 代码宿主侧测试 |
| `.codeartsdoer/specs/` | 13 个规格 / 40 份文档 | spec + design + tasks（gui_full_upgrade 另有 architecture_analysis） |
| 整个工作区 | 5,179+ 文件 | 含 MicroPython v1.22 全树与 1,516 文件整树备份 |

**最大的几个文件**：`gfx.c` 1,726 · `terminal.c` 2,209 · `wm.c` 1,201 · `loader.asm` 939 ·
`filemgr.c` 1,001 · `browser.c` 763 · `devstudio.c` 686 · `pinyin.c` 630 · `editor.c` 608 ·
`installer.c` 548 · `cjk_font.h` 9,285（4,437 个汉字的 16×16 与 24×24 点阵表）。

最新已知产物：`kernel_clean.bin` = **2,840,336 字节（≈2.84 MB / 5,548 扇区）**，
结束于 LBA 5,558；UEFI 盘 `FSOS_UEFI.vmdk` 3,840 KB。

---

## 三、架构总览

### 3.1 启动链（三条路径）

| 路径 | 链路 | 状态 |
|------|------|------|
| **BIOS/HDD** | `boot/boot.asm`（512B 引导扇区，A20 + int13h LBA/CHS 回退）→ `boot/loader.asm`（939 行，LBA 1..8 → 内核 0x100000）→ 长模式 | `fsos.py`/CI 的**当前验证路径**（QEMU BIOS） |
| **UEFI** | `boot/uefi/main.c`（476 行 PE32+）→ 从 ESP 按文件名读 `KERNEL.BIN` 到 `0x100000` | 由 `pack_uefi.py` 打包；**REPAIR_NOTES 声明未验证** |
| **ISO/El Torito** | `boot/iso_boot.asm`（411 行）→ unreal 模式 + int13h 扩展读 | **当前已损坏**（见 P0-5） |

**内核如何判断从哪条路径来**：没有显式标志。两条加载器都往**同一个物理地址 0x6400**
写不同魔数，由 `gfx_init` 嗅探：`'VBE2'`（BIOS/VBE，`gfx.c:303,408`）vs
`'GFXL'`（UEFI/GOP，`gfx.c:23,431`），都不匹配则回退 mode13h（`gfx.c:464-466`）。

**页表**由各加载器自行建立（非 C 代码），均为 4 级 + 2MB 大页 + 恒等映射 0–4GB，
但三套权限配置**互不一致**：

| | BIOS loader | ISO loader | UEFI loader |
|---|---|---|---|
| 表位置 | 固定 0x9000/A000/B000-E000 | 同上 | 7 个 AllocatePages 页 |
| 权限 | PD0 0x83（0–512MB），**512MB–1GB 用 0x87（含 US 位）** | 全部 0x83 | 全部 0x83（**无 US**） |
| FB 缓存 | WB | WB | GOP 区强制 **UC（0x93）** |

内核**永久沿用加载器的 CR3**——`paging_init()` 只读取并打印它（`paging.c:70-73`）。
这意味着 ring3 用户态在 UEFI 路径下依赖的 US 位可能缺失；
`first/output/Auto/vmware-uefi-serial.log:130-131` 记录的
`EXCEPTION #0x0D general protection at eip=0x1002CA cs=0x08`（在启动 ring3 进程后）
与内核里 `kernel.c:234` 那句"ring3 用户页表缺陷 → #GP/#PF 停机"的注释相互印证。

### 3.2 内核初始化顺序（`kernel/core/kernel.c:120-267`）

```
serial_init → kheap_init → gdt_init(TSS/ring3段) → syscall_init(EFER/STAR/LSTAR/SFMASK)
→ paging_init(仅读CR3) → pmm_init → e820总量读取 → drv_init_all(idt/pic/pit/vga/kb/mouse/ata/serial)
→ 安装检测("PSB1"@LBA 8388607, 未安装则进图形安装器) → user_init → proc_init → ramfs_init
→ sched_init(当前流成为PID 0) → lang_init → sched_run_test(2个测试线程) → linux_ensure_hello
→ vfs_init → config_init/syslog_init/watchdog_init/sysgui_init → net_init → bt_init
→ VFS自检 + shell自检 → launch_ring3 ×3 → "FSOS_BOOT_OK"哨兵 → sti → app_run()
```

启动哨兵 `FSOS_BOOT_OK` 写 COM1（`kernel.c:257`），是所有验证脚本与 CI 的权威成功判据。
注意 `sched_run_test()`（`kernel.c:175`）在**生产启动路径上无条件运行**：
两个内核线程各做 8 次、每次 300 万次自旋并向 COM1 打印。

### 3.3 内存布局

- 内核加载于 `0x100000`（平坦镜像，无 higher-half，`linker.ld:4`）
- 内核堆 `KHEAP_START=0x01800000`(24MB) – `KHEAP_LIMIT=0x1C000000`(448MB)
- `USER_SPACE_START=0x20000000`，`USER_SPACE_END=0xC0000000`，`USER_CODE_BASE=0x20020000`，
  `USER_STACK_TOP=0x20010000`，`USER_HEAP_BASE=0x22000000`
- Linuxulator：`LINUX_BASE=0x28000000`，`MMAP_BASE=0x30000000`，`LINUX_STACK_TOP=0x3F000000`
- MicroPython GC 堆：固定 8MB 窗口 @ `0x01000000`（`mpconfigport.h:84-89`），无映射无分配
- 解释器模块窗口各 1GB：CINT@`0x40000000`/LBA 4000000，JVM@`0x80000000`/LBA 6097152
- 磁盘 4GB（8,388,608 扇区）稀疏镜像；内核 LBA 9 起，数据区 LBA 7000 起

`layout.h` 是这个项目**最有价值的一份文档**：它记录了历史故障教训——
用户库曾硬编码在 LBA 64/65 而落在内核镜像内部，导致"保存数据 = 覆盖内核代码"
并表现为"偶发启动失败"；因此规定所有持久化区域必须集中定义、位于内核之后、互不重叠，
并由构建脚本做重叠校验（`kernel_build.py:459-461`）。

### 3.4 图形管线

- 绘制全部写入 `g_back`（kmalloc 后台缓冲），`gfx_flip()` 按行做脏比较后拷贝到
  前缓冲（`gfx.c:1548-1580`）；前缓冲为 mode13h 的 0xA0000、VBE LFB 或 GOP FB
- 32bpp 是唯一被激活的格式：`gfx.c:408-410` 要求 `bpp==32`
- 调色板：索引 0–31 为 6bit DAC（mode13h 语义），索引 160–184 为
  25 个 8bit 主题令牌（`COL_UI_BASE=160`）；6→8bit 扩展用 `(v*255+31)/63`
- **同一数值的 `format` 在两条路径上含义相反**：VBE `format==0` 表示红色在高字节
  （`gfx.c:338-342`），GOP `format==0` 表示红色在低字节（`gfx.c:451`）——一个易踩的陷阱
- 字体：ASCII 用内置 `boot/uefi/font8x8.h` 的 `g_font8x8[96][8]`
  （**字节=列，bit0=顶部**；`font8x8.h:14` 的注释写反了）；
  CJK 用 `cjk_font.h` 的 4,437 字 × 16×16 / 24×24 两张点阵表，二分查找
- 字高选择在运行期按屏幕高度决定：`gfx_height()>=900` 用 24×24，否则 16×16
  （`user/theme.c:205-208`）

### 3.5 用户态与应用族

`first/user/` 共 107 个文件。窗口管理器 `wm.c`（1,201 行）：

- **桌面图标**（`wm.c:204-212`）：此电脑、编辑器、Chrome、安全中心、系统日志、文档、FSOS 应用
- **开始菜单**（`wm.c:181-199`，17 项）：文件管理器、编辑器、终端、开发、设置、关于、用户、时钟、
  Python、C/C++、Java、磁盘工具、任务管理器、Chrome、安全中心、系统日志、注销
- **事件循环**：轮询式（每帧 `event_queue_poll_from_drivers()`），6 级优先级调度
  （上下文菜单 > 开始菜单 > 任务栏 > 窗口 > 桌面 > 键盘）
- **脏区合成**：`compositor_invalidate()` 收集至多 32 个矩形，`compositor_merge()`
  做两两合并（20px 增长），覆盖率 >70% 时升级为全屏重绘
- **快捷键表**驱动（`wm.c:572-587`，14 项），但用**完全相等**比较修饰键
  （`mods == g_hotkeys[i].mods`），任何多余修饰键都会让热键失效

**关键架构事实：`first/user/*` 是被编译进内核的**（`kernel_build.py:544` 与
`CMakeLists.txt:47-52` 都包含 `user` 目录），`app_run()` 运行在 PID 0、ring0。
真正以 ring3 运行的只有 3 个内嵌 ELF（`kernel.c:240-242`）。

### 3.6 语言运行时

- **MicroPython v1.22**：`micropython/ports/fsos/` 是完整裸机移植——自带 `libc/` 头、
  `mingw_compat.c`、NASM 版 `setjmp.asm`（134 行，含 XMM6-15 保存）与 `chkstk.asm`，
  以 `libfsos.a` 链接进内核。`krn` 模块暴露 28 个函数
- **CINT / JVM**（`first/modules/`，各约 530 行）：这是本项目**最值得称道的工程设计**——
  编译为带 `'OSM1'` 魔数 + ABI 版本 + 条目偏移 + CRC32 的 `.MOD`，
  从固定 VA 按需映射 PMM 页、校验头与 CRC、以 10 秒预算执行、运行后清零并解除映射。
  空闲时内核中不含任何解释器代码
- **Better terminal (pt) 移植**：`first/apps/pt/` 一份核心 + 两个后端（宿主 PySide6 / 内核文本），
  由 `bundle_pt.py --frozen` → `pyroot/bt.py` → `gen_frozen_fsos.c` 打包（已接入真实构建）

---

## 四、构建与验证体系

### 4.1 单一权威入口（最值得肯定的一次重构）

```
first/tools/fsos.py            # 唯一入口: build/verify/pack/checkenv/clean/run
  ├── host_platform.py         # 宿主探测（三平台 × 32/64 注入表，有单测）
  ├── build_config.py          # 常量表: 版本要求/编译标志/产物守卫
  ├── kernel_build.py          # 内核构建编排 (585 行)
  ├── build_micropython.py / build_userland.py
  ├── make_uefi_disk.py / pack_uefi.py / build_iso.py
  ├── artifact_check.py        # 产物校验（魔数/CRC/体积）
  ├── layout_parse.py          # layout.h 解析 + LBA 重叠校验
  └── verify_boot.py           # QEMU + FSOS_BOOT_OK 哨兵断言
```

`first/build-mingw.ps1` 已从 **465 行 PowerShell 编排退化为 62 行转发壳**
（`build-mingw.ps1:2-5`），`pack_iso.ps1` / `make_uefi_vm.ps1` / `run-qemu.ps1` /
`_boot_check.ps1` 等同样转发到 `fsos.py`。此举消除了长期的双构建系统漂移风险。

**退出码分层**（`fsos.py:5-8`）：`0` 成功 / `1` 构建失败 / `2` 产物校验失败 /
`3` 运行验证失败 / `4` 工具链缺失 / `5` 参数非法。
**增量构建**以 `.command.json` 记录实际 argv 签名，编译选项变化时正确失效。

### 4.2 产物守卫

内核魔数 `d65052e8`、模块魔数 `OSM1` + ABI 版本 + 条目范围 + 大小一致性 + CRC32、
引导扇区严格 512B、镜像尺寸 == `DISK_SECTORS*512`、模块 ≤ 2MB、
内核 ≤ 6991 扇区；另有 LBA 区域重叠校验。

### 4.3 测试（质量信号最强的一环）

`first/tools/tests/` 31–32 个文件，采用**把真实 `.c` 源文件 `#include` 进宿主测试程序**的手法：
在临时目录生成桩化的 `io.h`/`serial.h`/`vga.h`/`platform/*.h`，再 `#include "ata.c"`、
`#include "elf.c"`，直接断言内部行为（`ata_wait` 的轮询次数、ELF 边界、沙盒状态机）。

这是针对裸机代码**合理且真实**的测试策略，不是文本 grep 式假测试。
`REPAIR_NOTES.md:47-49` 记录在无 pytest 环境下用 unittest 跑通 **108 项**；
后续文档提到 127–135 项。另有 `tools/test_pt.py`（424 行）对终端应用做 9 段端到端自检。

### 4.4 CI 与验证方法论

`.github/workflows/ci.yml` 提供 ubuntu / windows / macos 三平台矩阵：
`checkenv → build → verify（QEMU 哨兵）→ pack --iso`，外加 `pytest` 作业。

验证方法论由项目自身记录在记忆文件中：
成功判据是串口哨兵 `FSOS_BOOT_OK`（而非"没有异常"）；
每次重打包前必须删除旧 VM 产物（残留 `.nvram` 会使用错误 EFI 配置）；
鼠标手感与中文观感只能由人在 VMware GUI 内确认。

---

## 五、工程亮点（应当保留并推广）

1. **`fsos.py` 统一构建驱动**：双构建系统收敛为单一入口，PowerShell 退化为兼容壳。
   退出码分层 + 产物守卫 + 跨平台注入表 + 增量构建，是成熟工程实践。
2. **可加载解释器模块 ABI**：固定 VA + 头部校验 + CRC32 + 时限预算 + 运行后清零解除映射。
   空闲内核零解释器代码——这是全项目最经得起推敲的设计。
3. **真实单元测试**：把内核 `.c` 连同桩化硬件头编译到宿主执行，能真正捕获回归。
4. **`layout.h` 的故障笔记**：把灾难性踩坑写成带因果链的注释，并配构建期校验。
5. **`REPAIR_NOTES.md` 的诚实边界声明**：明确列出未验证平台与未完成的安全工作。
6. **防御性细节**：`user.c:82-97` 的 `user_save` 先写后读回校验再提交超级块；
   `sysconf.c` 用 `_Static_assert` 锁 ABI 偏移；`idt.c` 用 `cs & 3` 做 ring3 故障隔离
   （用户态崩溃只杀进程）；`paging.c:138-144` 在拆分大页时正确处理 PAT 位。
7. **手工 ISO9660 + El Torito 打包**（`build_iso.py`）并自检 8 项不变量，不依赖 grub/xorriso。

---

## 六、问题与风险

### P0 — 已逐条核实为真实的缺陷

**1. 不存在真正的物理内存分配器**
`pmm_alloc_frame()` = `kmalloc(PMM_PAGE * 2)` + 对齐 + 在页前两字写元数据
（`kernel/core/pmm.c:17-28`，文件头注释也自承"backed by the identity-mapped kernel heap"）。
所谓"物理页帧"其实是内核堆（24MB–448MB）里的一块。`paging_map_4k` 随后把它以
`PG_USER|PG_RW` 别名映射进用户地址空间——**ring3 通过该别名可直接写内核堆、VFS 池，
乃至同样由 kmalloc 分配的页表本身**。内存隔离是名义上的。

**2. 完全没有用户指针校验**
全树不存在 `copy_from_user` / `copy_to_user`；`paging_is_user()` 仅出现 3 处
（`elf.c:64`、`sched.c:197,225`），**无一处用于系统调用参数**：

- `SYS_WRITE`（`syscall.c:78-83`）把 `a1` 当裸指针逐字节读到 COM1 → **ring3 任意内核内存泄露**
- `SYS_READ` / `SYS_LIST`（`syscall.c:104-110,129-133`）把用户指针直接交给 `ramfs_read/list`
- `SYS_SPAWN`（`syscall.c:134-140`）**忽略传入的名字**，只是用自己的 entry 复制一份自己
- `SYS_WAIT`（`syscall.c:143-145`）不校验 pid 是否存在，垃圾 pid 会永久自旋
- `SYS_BRK` 只能增长，用户内存无法回收

**3. 沙盒安全子系统不仅从未初始化，"测试"环节也是假的**
两层问题：

- `sandbox_admit()` 首行 `if (!g_sandbox_available) return 0;`（`sandbox_core.c:55`），
  而 `g_sandbox_available` 只在 `sandbox_init()` 中置 1（`sandbox_core.c:39`），
  **`sandbox_init()` 全树无调用点**（仅 `sandbox_core.h:9` 声明 + `sandbox_core.c:29` 定义）。
  ⇒ `updater.c:47,85` 的 `if (sandbox_admit(...))` 恒为假，7 个文件的沙盒实现无任何运行时效果。
- 更根本的是：`sandbox_test_run()` 把**软件包的路径字符串**当作字节码喂给虚拟机——
  `code = (const uint8_t*)pkg->path; len = strnlen(pkg->path, ...)`（`sandbox_runner.c:45-48`），
  然后 `vm_run_sandbox(code, len, ...)`（`:51`）；而 `verdict` 在此之前就已被预设为
  `SANDBOX_VERDICT_HARMLESS`（`:39`）。所谓"准入前强制沙盒测试"从未真正分析过任何程序。

配套问题：`permission_check()` 恒返回 1（`platform/permission.c:6-7`），
使 `sandbox_bypass.c:28`、`sandbox_policy.c:70`、`sandbox_trust.c:71,100` 的管理员门槛形同虚设；
绕行密码硬编码为 `"admin"`（`sandbox_bypass.c:9`）。

**4. `updater_verify()` 无条件返回成功**
`updater.c:27-30`：`int updater_verify(const char* path, const char* signature)
{ (void)path; (void)signature; return 1; }` ——**签名校验永远通过**。
同一文件的 `updater_check_version` 把当前版本复制成"最新版本"（`:14-19`）、
`updater_download` 忽略 URL 直接上报 100%（`:21-25`）、
`backup`/`rollback`/`install` 均为空操作。`uninstaller.c` 只有 11 行 `return 0`。
`updater.h` 却描述了一条完整的"检查→下载→验签→备份→安装→回滚"流水线。
（两者均无调用方。）

**5. ISO 引导加载器只读取 1 个扇区的内核（宏名不同步，回归缺陷）**
`build_iso.py:71` 注入 `-d KERNEL_SECTORS=%d`，而 `boot/iso_boot.asm:27-28` 读取的宏名是
**`KERNEL_SECT`**（`%ifndef` 缺省 `1`），实际使用处 `iso_boot.asm:172`
（`mov ecx, KERNEL_SECT`）。注入名与读取名不一致 ⇒ **CD 引导只把 2048 字节内核读入内存**，
ISO 必然无法启动。

这是 Python 化过程中的回归：旧脚本 `first/patch_iso_boot.py:35` 传的是**正确**的
`KERNEL_SECT={kernel_sectors}`。注意 `loader.asm`（BIOS 磁盘路径）用的确实是
`KERNEL_SECTORS`，`kernel_build.py:432` 也正确传了它——宏名是从磁盘路径误抄到 ISO 路径的。
`build_iso.py:68` 还使用了裸 `"nasm"` 而非 `facts.tools["nasm"]`。

**6. `fsos.py pack --vmdk` 是静默空操作且返回 0**
`cmd_pack` 三个分支条件（`fsos.py:236,244,252`）在只传 `--vmdk` 时**全部为假**，
函数什么也不做却 `return 0`（成功）。而 `first/make_hdd_vm.ps1:29` 正是转发
`pack --vmdk` ⇒ **"HDD VMware" 工作流产出为空但报告成功**。
（`pack --uefi --vmdk` 不受影响。）

**7. 分辨率偏好从错误的 LBA 读取（数据区 6000→7000 迁移的遗漏）**
`boot/loader.asm:782` 读取 **LBA 6020**，而内核的 sysconf 实际位于
**`LBA_SYSCONF = 7020`**（`layout.h:42`）。读到的扇区魔数不匹配 `'PSFC'`
（`loader.asm:799`），于是 `.ldp_done` 静默跳过 ⇒ **用户设置的显示分辨率在启动时被静默忽略**
（只有"按住 Shift"的 640x480 应急路径有效）。
这与 `layout.h:37-38` 记录的"数据区起点从 6000 迁移到 7000"完全对应——
迁移时更新了内核侧常量，漏掉了引导加载器里的字面量。

**8. "原生分辨率 + 抗锯齿文字"的渲染路径是死代码**
`gfx.c:436-457` 的 GOP 分支把 `g_scale = 1`、`g_font_scale = 1`、`g_off_x/y = 0`，
注释明确写着"the GOP framebuffer is the actual canvas. Legacy 320x200 assumptions are
removed here"。而 `g_scale` 在三个初始化路径（`gfx.c:292,344,454`）中**从未被设为 >1**。
后果：

- 整套抗锯齿字形函数（`gfx_glyph_aa`、`gfx_draw_char_over`、`gfx_draw_cjk_aa`）
  因 `if (g_scale > 1)` 守卫而不可达；
- `gfx_gop_present()` 的定点双线性放大路径在 `g_native` 下提前返回（`gfx.c:1635`）；
- `gfx.c:438-442` 计算并**打印** `ui_font_scale=2`，但 `:455` 应用的是 1 ——
  日志因此在撒谎（`vmware-uefi-serial.log:40` 的 `font_scale=0x2` 是未使用的计算值）。

这与 `.codebuddy/memory/2026-09-13.md` 记录的"GOP 原生路径改为 g_scale 放大图元 +
抗锯齿字体"以及 `gfx.h:28`/`mouse.c:18-20` 中描述的"GOP >1 scale (e.g. 3x)"均不符。
**实际的文字放大是 `cjk.c:107-113` 中的最近邻整数拉伸**（8×8 字形被拉到 12×16 单元，
列复制不均匀），而非抗锯齿。

**9. IDE / CMake 构建会链接失败**
`first/CMakeLists.txt:47-52` 只 glob `kernel/core`、`kernel/drivers`、`user/*.c`、`user/*.cpp`，
**不含 `platform/`**；而真实构建 `kernel_build.py:544` 的白名单是
`("kernel/core", "kernel/drivers", "user", "platform")`。
同时 `user/sandbox_*.c` 引用了只在 `platform/` 中定义的符号
（`permission_check`、`platform_save_file`、`host_get_platform` 等）。
`user/*.c` 的 glob 带 `CONFIGURE_DEPENDS` 会自动纳入新增沙盒文件，
但 `platform/*.c` 不会被纳入 ⇒ **CLion/CMake 构建预期出现 undefined reference**。
（未实际执行 cmake 验证；基于源码的强推断。）

### P1 — 一致性、配置与工具链缺陷

**10. 沙盒编译开关在真实构建中根本不存在**
`FSOS_SANDBOX_ENABLED` 唯一定义处是 `CMakeLists.txt:62-67`（项目自述 CMake 仅供 IDE），
真实构建 `kernel_build.py:132-135` → `build_config.py:28-34` 的 `flags_common`
**不含任何 `-D`**。`user/sandbox.h:10-12` 又 `#ifndef` 兜底为 1。
⇒ 交付内核里该宏恒为 1，规格中"`=OFF` 时产物与现状一致"的验收条件无法成立。

**11. 规划文档对版本控制与 CI 完全不可见**
`.codeartsdoer/.gitignore` 内容是一个裸 `*`，因此 **13 份规格文档全部被 git 忽略**；
`.codebuddy/`、`.workbuddy/`、`.idea/`、`.vscode/`、`.arts/` 同样在根 `.gitignore:38-42` 中被忽略。
⇒ 项目最有价值的意图文档（规格 + 记忆）只存在于这一台机器上。
更严重的是，三份文档引用的上游需求原件 **《修改.txt》在工作区中已不存在**
（`GUI_UPGRADE.md:3`、`GUI_DESIGN_FOUNDATION.md:3`、`DISPLAY_SETTINGS.md:3` 均引用它）。

**12. `bundle_pt.py` 的导入剥离正则误删函数内导入 → `theme` 命令崩溃**
`bundle_pt.py` 用 `^\s*(?:from\s+(?:core|pkg|kernel|host)\b|...)` 删除跨模块导入，
该正则带 `^\s*` 锚点因而**也命中函数体内的导入**。`bt.py:1886` 的
`from host.theme import set_theme` 被删除，但 `bt.py:1887` 的 `ok = set_theme(a)`
仍在 `try/except ImportError` 内——**`NameError` 不被捕获**，
会一路穿透到 `mp_entry.c:113-127` 的 nlr 兜底 ⇒ 在内核 BT 终端里输入 `theme dark`
会打印异常并**退回桌面**。`available_themes()` 同样未定义。

**13. `bt.py` 使用 `%` 格式化，而该特性被刻意关闭**
`MICROPY_PY_BUILTINS_STR_OP_MODULO` 因体积原因被禁用（`mpconfigport.h:35-38`，约 44KB），
但 `bt.py:1665,1669,1713,1746` 仍使用 `'[%s:%d] %s' % (...)` 形式。
⇒ `run <script>.sh` 与任何失败的 `.py` 运行会抛 `TypeError` 并**终止终端**。
打包器的兼容性门禁（`bundle_pt.py:192-223`）只检查 f-string 与 `\u` 转义，**未检查 `%`**。

**14. `python` 命令是空操作，可用的 REPL 无调用方**
`mp_entry.c:291-299`：在开启编译器的情况下，`MP_MODE_REPL` 分支直接 `return 1`。
因此 `terminal.c:387` 的 `python` 命令**什么都不做**。
真正可用的带缓冲 REPL `mp_fsos_run_buffered()`（`mp_entry.c:307-332`）只在
`lang_launch` 的 `src == NULL` 分支被调用，而 `lang_launch` 的所有调用点
（`editor.c:213`、`devstudio.c:318`、`terminal.c:1693`）都传非 NULL。
⇒ **交互式 MicroPython REPL 是不可达的死代码**，与 `first/README.md:136-150`
"`python` 进入 MicroPython REPL"的描述直接矛盾。

**15. `-Wl,--allow-multiple-definition` 掩盖了真实的符号冲突**
`legacy_compat.c` 定义了与 `gui.c` **同名但签名不同**的
`gui_title_bar`/`gui_button`/`gui_textbox`/`gui_dialog_confirm`。
两个文件都被编译（构建编译 `user/` 下所有 `.c`），链接靠
`kernel_build.py:226` 的 `--allow-multiple-definition` 让 `gui.c` "按字母序胜出"。
同一机制还掩盖了 `kstring.c` / `string.c` / MicroPython `string0.c` 之间
重复的 `memcmp`/`strlen`/`strcmp`/`memcpy`/`memset`。
这是一个会持续吞掉未来真实冲突的隐患。

**16. UEFI 磁盘的唯一结构校验器已过期，必然失败**
`validate_uefi_disk.py` 写死 `ESP_SECTORS = 131072`（`:12`）、
`PERSIST_LBA 3800/4095`（`:14-15`），而生成器 `make_uefi_disk.py` 实际用
`ESP_SECTORS = 67500`（`:43`）、`PERSIST 7000/9107`（`:81-82`）。
其自检断言在任何当前镜像上都不可能通过。（生成器 `:55,:75` 的注释也仍停留在旧值。）

**17. 关键常量三处手工同步，无自动校验**
模块 LBA 与区域边界同时硬编码在 `layout.h:52-54`、`make_uefi_disk.py:55-57`、
`user/module.h`（靠"必须完全一致"的注释维系）；
`layout.h:57` 注释写 `3791` 而实际算式为 `7000-9=6991`（`build_config.py:21` 用的是正确的 6991）；
`module.h:23` 注释 `MOD_JVM_LBA 136000` 与 `layout.h:53` 的 `6097152` 不符。

**18. 无依赖清单，`pyfatfs` 是未声明的硬依赖**
项目根与 `first/` 下没有 `requirements.txt` / `pyproject.toml`。
实际必需：`pyfatfs` + `fs`（`make_uefi_disk.py:38-39`，**UEFI/vmdk 打包必经**
且依赖一个手工 `pkg_resources` shim）、Pillow（截图/字体/壁纸工具）、可选 PySide6。
`env_report.py` 只检查 nasm/gcc/g++/python/qemu，未覆盖
`ar`/`nm`/`objcopy`/`make`/`qemu-img` 与上述导入 ⇒ `checkenv` 全绿后首次构建仍可能崩溃。

**19. 跨平台只完成了一半**
`host_platform.py` 的三平台注入表是真实且有单测的，但 `fsos.py build` 的第一步
`build_userland.py:230` 硬编码 `nasm -f win64`，`:50-51` 回退到
`C:/mingw64/bin`、`C:/msys64/mingw64/bin` ⇒ **Linux/macOS 上 `fsos.py build` 会失败**，
唯一绕法 `FSOS_SKIP_USERLAND=1` 未在文档中出现。
另有 `kernel_build.py:297-298` 依赖 `D:/Git/usr/bin` 下的 `touch.exe`。

**20. 文档与验证状态互相矛盾**

- `first/README.md` 仍自称 **"FSOS v0.2"**，描述"内核 610KB"、
  `image.img` 为"1.44MB 软盘/硬盘镜像"（实为 4GB 稀疏）、
  构建用 `.\build-mingw.ps1 -WithPython`、产物在 `output/vmware/FSOS.vmx`
  （实为 `first/output/Auto/FSOS_UEFI.vmx`）——全面脱节
- **三份文档给出互不相容的 GUI 完成度**：`GUI_UPGRADE.md:30` 称十阶段"均已落地"，
  同文件 `:3` 又自称历史记录；`GUI_DESIGN_FOUNDATION.md:3,139` 明确否定该结论、
  改以 17 阶段为基准并声明"不以文件数量估算虚假的总完成百分比"
- **13 份规格中 12 份的任务清单勾选率为 0%**（仅 `cross_platform` 达 94%，
  且其残留 6 项是已完成项的重复条目）。但勾选率并非进度信号——
  多个 0% 规格的产物（`font.c`、`glyph_cache.c`、`sandbox_*.c` 等）实际已存在于代码中
- `.codebuddy/memory/MEMORY.md:14` 断言"QEMU TCG 引导不了本镜像；ISO El Torito 会 triple fault，
  勿用"，但 `REPAIR_NOTES.md`(2026-10-01) 与 CI 都以 **QEMU BIOS 引导**为权威验证路径 → 记忆已过期
- 反向地，`MEMORY.md` 把 VMware UEFI 列为验证主路径，而 `REPAIR_NOTES.md:53` 明确声明
  "**尚未验证**实体硬件、VMware、UEFI、Linux/macOS 宿主构建"
- `kernel.c:234-235` 的 Linuxulator 自检被注释停用，理由即"并发 WIP 的 ring3 用户页表缺陷"

**21. 无根 README / 无版本库**
工作区根目录没有 `README.md`，唯一入口文档是过期的 `first/README.md`。
同时**不存在 `.git` 目录**（尽管有 60 行 `.gitignore` 与 `.github/workflows/ci.yml`；
记忆文件显示 2026-09-09 曾推送到 `3f52442`）。在"多 AI agent 并发修改同一工作区"的协作模式下，
脱离版本控制风险很高。

### P2 — 工作区卫生

**22. 构建产物与运行痕迹入库**
`first/output/`（`kernel.bin`、`image.img`、`uefi_disk.img`、`BOOTX64.EFI`、25+ 个 `serial_*.log`、
VMware/VNC 截图，甚至 4 个散落的 `.py` 脚本）、`first/build/`（284 个文件）、
`first/micropython/ports/fsos/build/`（345 个文件）、根 `build/`（829 个文件，
含 `gui-phase1..10` 构建与测试日志、`gui-preview/*.png`）、`iso/FSOS.iso`、
`first/` 下 18 个构建日志（UTF-16，内嵌 941 处 `E:\project\...` 绝对路径）。

**23. 约 45 个一次性调试脚本**
`first/tools/_*.py`（`_diag_*`、`_render_*`、`_ui5_*`、`_match*`、`_test_pyfatfs*`、
`_trim_kernel` 等）属于 CJK 字形取证、UI5 截图比对、pyfatfs API 试探留下的碎片。
全仓检索确认**没有任何真实构建/打包/校验脚本引用它们**，
且 `.gitignore:59` 已显式忽略 ⇒ 团队已识别，删除无风险。
另有 `_glyph_diff.txt`、`_render_out.txt`、`tests_v23_run.log` 未被任何规则覆盖。
另发现 `first/pyroot/_inflate_seg.py`（197 行）是一个**被截断的残留片段**——
第 1 行就是 `h)`，即从标识符中间开始，且内容与 `bt.py` 内已有的 `pkg/inflate.py` 段落重复。

**24. `first_bak_20260920/` 整树备份**
2026-09-20（GPT "FSOS_LanguageStudio v27" 合并前）的完整 `first/` 快照，共 **1,516 个文件**，
重复了整棵 MicroPython 源树（约 300+ 文件），且**缺少 `micropython/ports/` 目录**
⇒ 并非可构建的树。其 `user/` 只有 60 个文件（今 107），无 sandbox/network/PAL/十月 GUI 工作。
已被 `.gitignore:58` 忽略，但仍在工作区占用空间并干扰全文检索。

**25. 版本化 Markdown 文档膨胀**
`first/` 下 17 份 `*.md`，其中 V9/V19/V22/V23/V24/V25/V26/V27 等十份是一次性交付说明，
全部声明"未在本机验证"（`UI_FIRST_PRINCIPLES_V23.md:56` 甚至提醒
"不要把本包描述成'已在 VMware 实机验证'"）。

**26. 死代码与不可达功能（除 P0-8/14 外）**

| 位置 | 规模 | 状态 |
|------|------|------|
| `launcher.c` | 272 行 | 无任何调用方；`app_names[NAPP]` 从未被填充 |
| `platform/platform.c` | 14 行 | 全为桩，`platform/` 外无调用方 |
| `sysgui.c` 之外的 `compositor_snapshot_backdrop` | — | 函数体为空且注释自承占位 |
| `event_map_command_key` | — | 仅 `return key;`，无调用方 |
| 桌面新手提示 | — | `g_tip_until` 从未被赋予未来值，功能不可达 |
| `vm.c:197-199` `case 0x0A` | — | 空操作码 |
| `legacy_compat.c` | 47 行 | 死代码 + 与 `gui.c` 符号冲突（见 P1-15） |

**27. 资源与性能隐患**
`browser.c` 的静态占用约 **650 KB**（`g_body[65536]` + `g_lines[2200]` × 288 字节的 `bline_t`），
在内核仅有 640KB 常规内存约束的背景下代价很高；
`rtc_update()` 每帧执行两次完整的 CMOS 寄存器扫描（`wm.c:1149` 与 `shell.c:80`），
而该值每秒才变化一次；ring3 共享表面合成按像素调用 `gfx_pixel_idx`（`sysgui.c:287-293`）。

**28. 硬编码绝对路径（最严重几处）**

| 位置 | 内容 |
|------|------|
| `first/tools/write_uefi_vmx.py:4` | `out_dir = r"E:\project\clion\project_system\output"`（整个工具绑定单机路径） |
| `first/tools/sync_pt.py:23` | `DEFAULT_SRC = r'D:\better terminal_project\pt'`；`test_pt.py:10,139-140` 据此断言逐字节相等，换机器必然失败 |
| `first/verify_install.py:15-16` | `ROOT`/`ISO` 写死 `e:/project/clion/project_system/...` |
| `first/tools/build_userland.py:50-51` | `C:/mingw64/bin`、`C:/msys64/mingw64/bin`（**在真实构建路径上**） |
| `first/tools/kernel_build.py:297-298` | `D:/Git/usr/bin` 探测 `touch.exe`（**在真实构建路径上**） |
| `first/build-mingw.ps1:39-41` 等 7 个脚本 | `C:\Users\Administrator\AppData\Local\Programs\Python\Python31{2,3,4}\python.exe` |

**29. `.gitignore` 覆盖不全**
未覆盖 `first/micropython/ports/fsos/build/`（最大的一块产物）、`*.ELF`
（`first/HELLO.ELF`、`FORK.ELF`、`EXEC.ELF`）、`first/output/*.png`（只忽略了 `fsos_*.png`）、
`first/output/*.py`、`.cache/`。另外 `.gitignore:32` 写的是 `first/python_terminal/`，
而实际目录在**工作区根**，等于未生效。

**30. 认证与凭据（部分为已声明的产品选择）**
内核侧 `user.c:15-20` 明文存储、`:29-35` 早退比较（时序可变）、默认 `admin/admin`、`guest/guest`；
`installer.c:447,501-503` 默认勾选创建 `guest/guest` 账户。
`REPAIR_NOTES.md:55` 与 `crypto.h:4-5` 说明这是用户明确要求保留的格式，
`crypto.c`（真实 XTEA，但固定全零 IV、无认证、无 KDF）只被 `seccenter.c:35` 的演示按钮调用。
另外 `first/apps/pt/users_data.json` 明文保存 `root`/`root` 及一个遗留账户
（密码为单个空格）——虽属宿主侧演示数据，但不应随源码分发。

**已作为"已知边界"声明、不再计为缺陷**：教学级定位、无用户态隔离、
多用户为仿真（终端恒 root）、C/C++ 与 Java 为自制子集解释器
（`cint_mod.c`/`jvm_mod.c` 实为同一套 530 行 AST 求值器，无 `char`/`void`/数组/指针/字符串，
AST 上限 512 节点，却自称"C/C++ 25"与"Java 26 SE"——措辞仍建议收敛）。

---

## 七、建议行动

### 立即（P0）

1. **修 ISO 宏名**：`build_iso.py:71` 的 `KERNEL_SECTORS=` 改为 `KERNEL_SECT=`，
   `:68` 的裸 `"nasm"` 改为 `facts.tools["nasm"]`；修完后**实际烧一次 ISO 并用 QEMU `-cdrom` 验证**。
2. **修引导加载器的显示偏好 LBA**：`loader.asm:782` 的 `6020` 改为
   `LBA_SYSCONF`（7020），或让构建脚本从 `layout.h` 注入，杜绝再次漂移。
3. **修 `pack --vmdk`**：`fsos.py:236-254` 补上 vmdk 分支或明确返回 `EXIT_ARGS`，
   消除"成功但无产物"的静默陷阱。
4. **引入 `copy_from_user` / `copy_to_user`**，对所有带指针的系统调用参数做范围校验。
   这是投入产出比最高的一项加固。
5. **给 `pmm` 换真实实现**（基于 e820 的位图或空闲链表），停止把内核堆的帧别名给 ring3；
   同时修 `paging_clone_kernel` 共享叶子帧（`paging.c:55-56`）与
   `paging_clone_full` 的 1024 页硬上限（`paging.c:239-243`）。
6. **决定沙盒与更新器的去留**：要么调用 `sandbox_init()` 并让 `sandbox_test_run()`
   真正执行被测程序、`updater_verify()` 真正验签；要么把整套代码与规格
   一并标记为"未接线"并从交付物中移除。当前的中间状态会误导所有读者。
7. **修正 CMake 源目录**：`CMakeLists.txt:47-52` 加入 `platform/*.c` 与 `platform` 头目录，
   与 `kernel_build.py:544` 对齐；更彻底的做法是两边都从 `build_config.py` 读取目录白名单。

### 短期（P1）

8. 澄清渲染现实：要么真正启用 `g_scale>1` 的抗锯齿路径，
   要么删除那些不可达的 AA 函数并更正 `gfx.h:28`、`mouse.c:18-20`、
   `MEMORY.md`(2026-09-13) 与 README 中关于"原生路径 + 抗锯齿"的描述；
   同时移除 `gfx.c:438-442` 那句会误导的日志。
9. 修 `bundle_pt.py` 的导入剥离正则（锚定到行首不加 `\s*`，或改用 AST），
   并在兼容性门禁中加入 `%` 格式化检查；为 `bt.py` 补上 `theme` 路径的回归测试。
10. 让 `python` 命令接到可用的 `mp_fsos_run_buffered()`，或从 README 中删除该功能说明。
11. 用 `if (longjmp) ... else` 之外的手段消除 `--allow-multiple-definition`：
    先修 `legacy_compat.c` 与 `gui.c` 的符号冲突，再把该链接选项从
    `kernel_build.py:226` 与 `CMakeLists.txt:41` 移除，让重复定义重新成为硬错误。
12. 让 `validate_uefi_disk.py` 的常量从 `layout_parse.load_layout()` 派生（或删除该失效校验器）；
    同理收敛模块 LBA 的三处副本。
13. 把 `FSOS_SANDBOX_ENABLED` 等编译开关真正接进 `build_config.py:flags_common`。
14. 新增 `requirements.txt`（`pyfatfs`、`fs`、`Pillow`，可选 `PySide6`），
    并扩展 `env_report.py` 覆盖 `ar`/`nm`/`objcopy`/`make`/`qemu-img` 与这些导入。
15. 让 `build_userland.py` 使用 `HOST_NASM_FMT` / `inj.asm_fmt` 而非硬编码 `win64`，
    或把 `FSOS_SKIP_USERLAND` 升级为文档化的正式开关。
16. 重写 `first/README.md`（当前自称 v0.2）或新建根 `README.md`，
    统一 GUI 完成度口径（废弃 `GUI_UPGRADE.md` 的"十阶段已落地"结论），
    并明确标注"BIOS/QEMU 已验证；UEFI/VMware/实机**未**验证"。
17. 更新 `.codebuddy/memory/MEMORY.md`，删除已被 2026-10-01 修复推翻的
    "QEMU 不可用 / El Torito triple fault"结论。

### 中期（P2 — 卫生）

18. **把工作区纳入版本控制**，并修正 `.codeartsdoer/.gitignore` 的裸 `*`
    （改为忽略产物而非全部内容），让规格与记忆进入版本库——
    这是全项目唯一一份需求意图记录，目前只存在于单机。
19. 补齐根 `.gitignore`（`first/micropython/ports/fsos/build/`、`*.ELF`、
    `first/output/*.png`、`first/output/*.py`、根 `python_terminal/`）；
    删除 `first_bak_20260920/`（或压缩归档到工作区之外）。
20. 删除 45 个 `_*.py` 与 `_glyph_diff.txt`、`_render_out.txt`、`tests_v23_run.log`、
    被截断的 `pyroot/_inflate_seg.py`、`first/micropython/ports/fsos/make_test.log`；
    清理 `first/output/` 中的 4 个散落脚本与 `first/{HELLO,FORK,EXEC}.ELF`。
21. 把 V9–V27 等版本化文档归入 `docs/history/`，
    保留 `REPAIR_NOTES.md` 与 `layout.h` 作为权威参考；
    删除与 `.vscode/` 逐字节重复的 `.arts/*.json`。
22. 清理 `build-mingw.ps1:39-41` 等 8 处硬编码 Python 路径，
    以及 `write_uefi_vmx.py:4`、`verify_install.py:15-16` 的绝对路径。
23. 把 `test_pt.py` 对 `D:\better terminal_project\pt` 的强依赖改为可跳过条件。

---

## 八、总体结论

FSOS 的**功能广度**与**工程化配套**（统一构建驱动、产物守卫、真实单测、三平台 CI、
规格驱动开发流程、可加载解释器模块 ABI）都达到了业余内核项目中相当少见的水准，
`layout.h` 的故障笔记与 `REPAIR_NOTES.md` 的边界声明尤其体现了成熟的工程态度。

但它当前的真实身份是——**一个 ring0 单体内核 + ring3 演示外壳**：
GUI 整个编译进内核运行在 PID 0，物理内存分配器是对 `kmalloc` 的包装，
系统调用不校验用户指针。这三点决定了它的"安全隔离"目前只是架构意图。

更值得注意的是这次分析暴露的**系统性落差**：沙盒从未初始化且其"测试"逻辑
把路径字符串当字节码执行、`updater_verify` 永远返回成功、
抗锯齿渲染路径因 `g_scale` 恒为 1 而完全不可达、`python` 命令是空操作、
十份规格勾选率为 0（**此条已过时：当前 `kernel_completion`、`cross_platform`、
`display_ux_overhaul` 等规格已有大量 `[x]`；以 `.codeartsdoer/specs/*/tasks.md` 实况为准**）、
三份文档对 GUI 完成度给出互不相容的结论。
这些不是零散 bug，而是"声明的能力"与"实际接线"之间的普遍性脱节。

构建侧还有三个**修复成本极低但影响直接**的破口：ISO 因宏名不同步只读 1 个扇区内核、
`pack --vmdk` 静默空操作、显示分辨率偏好从错误的 LBA（6020 vs 7020）读取。

建议的优先顺序很清晰：**先让声明与事实一致**（清理未接线功能或接通它们、
修正三处构建缺陷、重写文档），**再补真实隔离**（`copy_from_user` + 真实帧分配器）。
项目已经具备验证这一切的基础设施（哨兵断言 + 宿主侧单测 + 产物校验 + LBA 重叠检查），
缺的不是能力，而是让"已完成"这个词重新变得可信。

---

*本报告基于 2026-11-01 工作区静态源码与文档，所有 P0 条目在当时均通过直接阅读代码核实。
当时因环境限制未执行构建/测试；**这些限制已由 2026-11-22 实测覆盖**：`fsos.py build` PASS、
`fsos.py verify` PASS（FSOS_BOOT_OK）、全量 1264 项 unittest 全绿（1 跳过）。
P0-9（CMake 链接失败）当时为静态推断，未被本轮实测专门覆盖，仍需单独复核。*

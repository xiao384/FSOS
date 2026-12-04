# FSOS — 自由安全操作系统 / Freedom Security OS

FSOS 是一个**从零编写的 x86-64 裸机爱好操作系统**：自研引导链、抢占式调度器、
ring3 用户态与 `syscall/sysret`、VFS 与磁盘文件系统、UEFI GOP / VBE 图形栈、
窗口管理器与桌面应用族，以及逐步开发的 Linux ELF 兼容层。
默认构建已移除内置 MicroPython、自制 C / JVM 编程环境；终端接入真实 BusyBox。
自研内核保留，OpenSSH 和原版 VS Code 尚未达到可运行状态，详见
[`Linux 终端兼容范围`](first/LINUX_TERMINAL.md)。

本文件是**仓库总入口**。组件级说明见 [`first/README.md`](first/README.md)；
构建/运行链路的历史修复记录见 [`first/REPAIR_NOTES.md`](first/REPAIR_NOTES.md)；
包含证据行号的历史静态分析见 [`PROJECT_ANALYSIS.md`](PROJECT_ANALYSIS.md)，当前验证状态见第五节。

---

## 一、仓库结构

```
project_system/
├── CMakeLists.txt              # 仅供 IDE/CLion: add_subdirectory(first)
│                               #   交付构建使用 tools/fsos.py
├── first/                      # ★ 全部真实来源
│   ├── layout.h                # 磁盘布局唯一权威定义 (LBA 常量 + 历史故障教训)
│   ├── REPAIR_NOTES.md         # 2026-10-01 修复记录 + 验证边界声明 (权威)
│   ├── tools/fsos.py           # ★ 唯一构建/打包/验证入口
│   │   ├── host_platform.py    #   宿主平台差异的唯一分支点 (三平台注入表)
│   │   ├── kernel_build.py     #   内核构建编排
│   │   ├── make_uefi_disk.py   #   GPT + FAT32(ESP) UEFI 磁盘镜像
│   │   ├── pack_uefi.py        #   UEFI 磁盘 → vmdk/VMX (qemu-img)
│   │   ├── build_iso.py        #   El Torito ISO 打包
│   │   ├── verify_boot.py      #   QEMU + FSOS_BOOT_OK 哨兵断言
│   │   ├── env_report.py       #   checkenv 实现
│   │   └── tests/              #   宿主侧真实 C 代码单元测试
│   ├── boot/ kernel/ user/ platform/ userland/   # 引导 / 内核 / 用户态 / 平台层
│   ├── apps/pt/                # Better terminal 移植 (一份核心 + 宿主/内核两个后端)
│   ├── micropython/ports/fsos/ # MicroPython 裸机端口 (含 NASM setjmp/chkstk)
│   ├── output/                 # 构建产物 (已被 .gitignore 忽略)
│   └── iso/FSOS.iso            # ISO 产物 (已忽略)
├── requirements.txt            # 宿主 Python 依赖清单 + 非 Python 依赖说明
├── .codeartsdoer/specs/        # 13 个规格目录 (spec/design/tasks) —— 需求意图唯一记录
├── .codebuddy/memory/          # 协作记忆 (本项目决策与踩坑记录)
├── .workbuddy/memory/          # 另一协作代理的早期记忆
└── first_bak_20260920/         # 2026-09-20 合并前的整树快照: 已过期、不可构建,
│                               #   已被 .gitignore 忽略, 建议整体删除或移出工作区
```

`first/` 是真正的项目主体；根 `CMakeLists.txt` 只是把它挂进 IDE。构建链的
**唯一权威入口是 `first/tools/fsos.py`**，`first/*.ps1` 已退化为转发壳。

---

## 二、构建与验证（唯一推荐流程）

在仓库根目录执行：

```bash
python first/tools/fsos.py checkenv    # 工具链 + Python 包自检 (缺项给出安装命令)
python first/tools/fsos.py build       # boot + loader + kernel + 用户态应用 → first/output/image.img
python first/tools/fsos.py verify      # QEMU 启动 + 串口 "FSOS_BOOT_OK" 哨兵断言
python first/tools/fsos.py pack --iso  # El Torito ISO → first/iso/FSOS.iso
python first/tools/fsos.py run         # 无头启动验证（最长等待 120 秒）
python first/tools/fsos.py clean       # 清理构建中间/产物目录
```

- **成功判据是串口出现 `FSOS_BOOT_OK`**（内核 `kernel.c` 在到达 GUI 前写入 COM1），
  不是"没有异常"。`verify` 会断言该哨兵。
- `verify` 使用临时磁盘快照，每次运行的串口、QEMU stderr 与 `display.json`
  保存在 `first/build/verify/<唯一运行目录>/`。验证器不可用、超时、进程提前退出或
  观察期间出现致命内核异常均失败。
  可加 `--assert-selftest 7 --assert-init-stages --settle 2` 检查初始化记录；
  自检的合法 `skip` 会明确报告，不表示该项已通过。
- 退出码分层：`0` 成功 / `1` 构建失败 / `2` 产物校验失败 / `3` 运行验证失败 /
  `4` 工具链缺失 / `5` 参数非法。
- `pack` 目标：`--iso`（ISO）、`--uefi` 与 `--vmdk`（UEFI 磁盘 + vmdk/VMX，产物在
  `first/output/Auto/`）。不带目标参数时默认打 ISO。
- 环境变量：`FSOS_SKIP_USERLAND=1` 跳过 `userland/` 用户态程序构建（无 MinGW/binutils 时）；
  `FSOS_CC` / `FSOS_CXX` / `FSOS_NM` / `FSOS_OBJCOPY` / `FSOS_AR` / `FSOS_CROSS_PREFIX`
  覆盖工具选择；`FSOS_PLATFORM_OVERRIDE` 覆盖宿主平台探测。
- Windows 兼容壳（内部转发到 `fsos.py`）：`first/build-mingw.ps1`（build）、
  `first/pack_iso.ps1`、`first/make_uefi_vm.ps1`、`first/run-qemu.ps1`、`first/_boot_check.ps1`。

---

## 三、运行镜像

### QEMU（目前唯一被验证过的路径）

```bash
python first/tools/fsos.py verify --timeout 30 --no-gdb
# UEFI + GOP 1920×1080：
python first/tools/fsos.py verify output/uefi_disk.img --firmware uefi --no-gdb --resolution 1920x1080 --display-device std --vgamem-mb 32 --settle 3
# 交互式窗口运行（临时快照）：
qemu-system-x86_64 -drive file=first/output/image.img,format=raw -snapshot -m 256
```

登录账户：`admin` / `admin`（管理员），`guest` / `guest`（普通用户）。
首次启动或磁盘用户数据损坏时会自动重建默认账户。

### VMware（产物可生成，但未验证）

```bash
python first/tools/fsos.py pack --uefi --vmdk
# 产物: first/output/Auto/FSOS_UEFI.vmdk + FSOS_UEFI.vmx (UEFI 固件)
```

用 VMware Workstation/Player 打开 `first/output/Auto/FSOS_UEFI.vmx`。
重打包会更新 vmdk/VMX，需保留旧系统状态时先备份。若已有虚拟机沿用旧 EFI 启动配置，
关闭虚拟机后备份并检查其 `.nvram`。

### ISO

```bash
python first/tools/fsos.py pack --iso     # → first/iso/FSOS.iso
# 从光盘启动，使用现有 FSOS 镜像提供数据盘（临时快照）：
python first/tools/fsos.py verify iso/FSOS.iso --mode cdrom --data-disk output/image.img --no-gdb --assert-selftest 7 --assert-init-stages --settle 5
```

`first/make_iso.py` 是早期的**软盘仿真**打包器，它断言输入镜像恰为 1.44MB，
而当前 `image.img` 是 4GB 稀疏镜像，因此请使用 `fsos.py pack --iso`（`build_iso.py`）。
当前 ISO 是 BIOS El Torito 启动介质；仅挂光盘时可以进入桌面，但没有 ATA 数据盘，
`fsmount` 自检为 `fail/notready`，BusyBox 和持久化功能不能据此视为可用。
显式传入 `--data-disk` 后可运行 BusyBox 并使用数据盘文件系统；工具固定从光盘启动，
光盘不可启动时不会回退硬盘。两份输入必须不同，原数据盘写入由 QEMU 临时快照隔离。
`fsos.py verify` 的相对镜像路径以 `first/` 为基准。

---

## 四、前置条件

Python 包与完整依赖说明见 [`requirements.txt`](requirements.txt)：

- **Python 包**：`pyfatfs` + `fs`（UEFI/vmdk 打包硬依赖）、`Pillow`（截图/字体/壁纸工具）、
  可选 `PySide6`（`apps/pt` 宿主 GUI）。
- **非 Python 工具链**：MinGW-w64 `gcc`/`g++`（Windows）或 `gcc`/`g++`（Linux）或
  `x86_64-elf-gcc`（macOS）、NASM ≥ 2.14、GNU `nm`/`objcopy`/`objdump`、
  `qemu-system-x86_64` 与 `qemu-img`。`ar`、`make` 仅用于遗留运行时的独立构建。

`checkenv` 在独立进程中使用磁盘打包器的兼容路径检测 `pyfatfs`/`fs`，
避免因新版 setuptools 不含 `pkg_resources` 而误报缺包。

`python first/tools/fsos.py checkenv` 会逐项检查以上内容（含版本与安装命令）。

---

## 五、验证状态（诚实声明）

以下为 **2026-11-27 本机实测**；`REPAIR_NOTES.md` 的 2026-10-01 结论只代表当时状态。

| 项目 | 状态 |
|------|------|
| Windows/MinGW 宿主构建 | **通过**；内核 2,053,856 字节，BIOS/UEFI/ISO 产物已更新 |
| QEMU **BIOS** 引导 | **通过**；256MB，7 个核心初始化阶段与全部 7 项自检通过；另已验证 `--no-hpet` 的 PIT 回退 |
| 用户程序演示 | 本轮 BIOS/UEFI/ISO 串口可见原生 ring3 演示完成；完整 `verify_runtime.py` 验收仍引用 2026-10-01 历史记录 |
| 宿主侧单元测试 | 开发前全量 **1278 项，1 项跳过**；上一轮相关 109 项通过，本轮 timer / ISO 数据盘等相关 **103 项全部通过**；未再次运行全量 |
| **UEFI 引导** | **通过**；QEMU OVMF、GOP **1920×1080**、初始化与全部 7 项自检通过 |
| BIOS / UEFI 真实终端 | **通过**；BusyBox `echo` / `pwd` / `cd` / `ls`、SSH 未安装提示、关闭窗口；每步输出保存在 JSON 报告 |
| **VMware 运行** | **未验证**；vmdk/VMX 已成功生成 |
| **实体硬件** | **未验证** |
| **Linux / macOS 宿主构建** | **未验证**（CI 有三平台矩阵，但本机无法替代实际验收） |
| **ISO / El Torito 引导** | **配套数据盘通过全部 7 项自检**，BusyBox 基础命令、嵌套目录创建/切换/删除及关闭终端通过；CD-only 仍为 `fsmount fail/notready` |
| **图形安装器写盘流程** | **未验证**（安装器依赖的内嵌镜像 `install_image` 由 `boot/install_payload.asm` 提供，而当前构建链既不汇编该文件、工作区也没有它 `%include` 的 `install_inc.inc`） |

本轮构建、打包与验证日志在 `build/development-20261127-iso-data/`；上一轮证据与
原镜像备份在 `build/development-20261127-203644/`，逐次启动报告在 `first/build/verify/`。
timer 自检已移至原安全开中断边界之后，必须观察到 IRQ tick 增长才通过；冻结计数器会失败。
`skip` 不是自检通过；启动验证也不替代完整应用、实体硬件或安装器验收。

**文档角色界定**（避免把历史当现状）：
- [`PROJECT_ANALYSIS.md`](PROJECT_ANALYSIS.md) = **修复前基线快照**，第六节是历史缺陷（含证据行号），
  用于理解根因，**不是当前缺陷清单**；
- [`FIXES.md`](FIXES.md) = 针对基线的修复记录（其自身声明"未编译未测试"，该声明已被
  本表对应范围内的实测覆盖）；
- 当前事实以本表 + `first/README.md` + 近期 `*_20261115.md` 为准。

基线复核时直接观察到的偏差（**历史结论，部分已过时**）：

- **内嵌 Python 运行时已整体移除**（不再是"空操作待修复"）：交付构建不编译 MicroPython，
  终端走 Linux/BusyBox shell。历史描述中 `mp_fsos_run` 的空实现只是退役过程的一环，
  不要据此计划"接通 REPL"。
- **终端有两套且易混淆**：桌面「终端」= ring3 用户态终端（`first/userland/terminal.c`，
  提示符 `fsos$ `，走 `fsos_shell` 调 BusyBox）；内核内 C 终端（`first/user/terminal.c`）已
  无桌面入口。因此 `bt` / Better terminal 确实无法从桌面进入——这是**已确认的当前事实**，
  不是历史推断。
- **测试断言过时问题已于 2026-11-22 修复**：`test_terminal_app.py` 等指标已更新，
  全量 1264 项通过；旧文档"pytest 预计失败"的结论不再成立。
- 图形安装器写盘路径**未接线**（`install_image` / `install_inc.inc` 缺失，同上表）。
- `first/run-vmware.ps1` 优先使用 `first/output/Auto/FSOS_UEFI.vmx`，旧
  `first/output/vmware/FSOS.vmx` 仅作为兼容回退路径。

---

## 六、文档导航

| 文档 | 内容 |
|------|------|
| [`first/README.md`](first/README.md) | 功能总览、GUI、终端命令、磁盘布局（引用 `first/layout.h`） |
| [`first/REPAIR_NOTES.md`](first/REPAIR_NOTES.md) | 2026-10-01 修复记录与**验证边界**（权威） |
| [`PROJECT_ANALYSIS.md`](PROJECT_ANALYSIS.md) | 全项目静态分析：架构、亮点、P0/P1/P2 缺陷与建议 |
| [`first/GUI_DESIGN_FOUNDATION.md`](first/GUI_DESIGN_FOUNDATION.md) | GUI 设计系统审计与**当前权威完成度**（17 阶段口径） |
| [`first/GUI_UPGRADE.md`](first/GUI_UPGRADE.md) | 历史实施记录（"十阶段已落地"的结论已被上文取代） |
| [`first/REPAIR_NOTES.md`](first/REPAIR_NOTES.md) · `first/layout.h` | 磁盘布局与历史故障教训（`layout.h` 是布局的唯一权威定义） |
| `.codeartsdoer/specs/` | 13 个规格目录（spec / design / tasks）—— 需求意图唯一记录 |
| [`first/apps/pt/README.md`](first/apps/pt/README.md) | Better terminal 移植说明 |

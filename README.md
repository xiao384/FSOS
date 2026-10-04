# FSOS — 自由安全操作系统 / Freedom Security OS

FSOS 是一个**从零编写的 x86-64 裸机爱好操作系统**：自研引导链、抢占式调度器、
ring3 用户态与 `syscall/sysret`、VFS 与磁盘文件系统、UEFI GOP / VBE 图形栈、
窗口管理器与桌面应用族，并内嵌 MicroPython 1.22 运行时、自制 C / JVM 子集解释器
（以可加载 `.MOD` 模块形式按需载入）与 Linux ELF 兼容层。

本文件是**仓库总入口**。组件级说明见 [`first/README.md`](first/README.md)；
构建/运行链路的诚实边界声明见 [`first/REPAIR_NOTES.md`](first/REPAIR_NOTES.md)；
包含证据行号的完整静态分析（已确认缺陷清单）见 [`PROJECT_ANALYSIS.md`](PROJECT_ANALYSIS.md)。

---

## 一、仓库结构

```
project_system/
├── CMakeLists.txt              # 仅供 IDE/CLion: add_subdirectory(first)
│                               #   注意: 它不是交付构建入口, 且与真实构建的源目录白名单
│                               #   并不完全一致 (见 PROJECT_ANALYSIS.md P1-9)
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
│   └── output/                 # 构建产物 (已被 .gitignore 忽略)
├── iso/FSOS.iso                # ISO 产物 (已忽略)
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
python first/tools/fsos.py build       # boot + loader + kernel + 解释器模块 → first/output/image.img
python first/tools/fsos.py verify      # QEMU 启动 + 串口 "FSOS_BOOT_OK" 哨兵断言
python first/tools/fsos.py pack --iso  # El Torito ISO → iso/FSOS.iso
python first/tools/fsos.py run         # 用 QEMU 窗口运行 image.img
python first/tools/fsos.py clean       # 清理构建中间/产物目录
```

- **成功判据是串口出现 `FSOS_BOOT_OK`**（内核 `kernel.c` 在到达 GUI 前写入 COM1），
  不是"没有异常"。`verify` 会断言该哨兵。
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
python first/tools/fsos.py run
# 等价于: qemu-system-x86_64 -drive file=first/output/image.img,format=raw,index=0,media=disk
```

登录账户：`admin` / `admin`（管理员），`guest` / `guest`（普通用户）。
首次启动或磁盘用户数据损坏时会自动重建默认账户。

### VMware（产物可生成，但未验证）

```bash
python first/tools/fsos.py pack --uefi --vmdk
# 产物: first/output/Auto/FSOS_UEFI.vmdk + FSOS_UEFI.vmx (UEFI 固件)
```

用 VMware Workstation/Player 打开 `first/output/Auto/FSOS_UEFI.vmx`。
重打包前请删除旧的 vmdk/`.nvram`/VMX（残留 `.nvram` 会沿用错误的 EFI 配置）。

### ISO

```bash
python first/tools/fsos.py pack --iso     # → iso/FSOS.iso
```

`first/make_iso.py` 是早期的**软盘仿真**打包器，它断言输入镜像恰为 1.44MB，
而当前 `image.img` 是 4GB 稀疏镜像，因此请使用 `fsos.py pack --iso`（`build_iso.py`）。

---

## 四、前置条件

Python 包与完整依赖说明见 [`requirements.txt`](requirements.txt)：

- **Python 包**：`pyfatfs` + `fs`（UEFI/vmdk 打包硬依赖）、`Pillow`（截图/字体/壁纸工具）、
  可选 `PySide6`（`apps/pt` 宿主 GUI）。
- **非 Python 工具链**：MinGW-w64 `gcc`/`g++`（Windows）或 `gcc`/`g++`（Linux）或
  `x86_64-elf-gcc`（macOS）、NASM ≥ 2.14、GNU `ar`/`nm`/`objcopy`/`objdump`、
  `make` 或 `mingw32-make`、`qemu-system-x86_64` 与 `qemu-img`。

`python first/tools/fsos.py checkenv` 会逐项检查以上内容（含版本与安装命令）。

---

## 五、验证状态（诚实声明）

`first/REPAIR_NOTES.md:53` 的原文（权威表述）：

> - 本次验证针对 Windows/MinGW 与 QEMU BIOS 引导。尚未验证实体硬件、VMware、UEFI、Linux/macOS 宿主构建。

据此：

| 项目 | 状态 |
|------|------|
| Windows/MinGW 宿主构建 | **已验证**（2026-10-01 修复记录；完整镜像与 CMake 构建均通过） |
| QEMU **BIOS** 引导（`FSOS_BOOT_OK` 哨兵） | **已验证**（256MB / 1024MB 两档内存；CI 亦以此为权威验证） |
| 用户程序演示（原生 ELF / Linux ELF / 子进程等待） | **已验证**（`tools/verify_runtime.py`，同上记录） |
| 宿主侧单元测试 | **已验证**（无 pytest 环境下 108 项 unittest 通过；后续文档提到 133–135 项） |
| **UEFI 引导** | **未验证** |
| **VMware 运行**（含 vmdk/VMX 产物） | **未验证** |
| **实体硬件** | **未验证** |
| **Linux / macOS 宿主构建** | **未验证**（CI 有三平台矩阵，但本机无法替代实际验收） |
| **ISO / El Torito 引导** | **未验证**（且分析报告记录过引导加载器宏名不同步缺陷，见 `PROJECT_ANALYSIS.md` P0-5） |
| **图形安装器写盘流程** | **未验证**（安装器依赖的内嵌镜像 `install_image` 由 `boot/install_payload.asm` 提供，而当前构建链既不汇编该文件、工作区也没有它 `%include` 的 `install_inc.inc`） |

> 本次文档整理**没有重新运行任何构建、测试或 QEMU**（整理环境无法启动 `pwsh`），
> 上表"已验证"一栏来自项目自身的记录文件，不是本次实测结论。

**已知缺陷**（未在本仓库修复，逐条带证据行号）见
[`PROJECT_ANALYSIS.md`](PROJECT_ANALYSIS.md) 第六节。其中本次文档整理直接复核到的偏差：

- 终端 `python` 命令当前是**空操作**：`first/user/terminal.c:387` 调用
  `mp_fsos_run(MP_MODE_REPL)`，而 `first/micropython/ports/fsos/mp_entry.c:291-299`
  在开启编译器时直接 `return 1`（可用的缓冲式 REPL 在 `mp_fsos_run_buffered`，无调用方）。
- 桌面/开始菜单的「终端」派生的是 **ring3 用户态终端**（`first/userland/terminal.c`，
  提示符 `FSOS> `，9 条命令）；**内核内 C 终端**（60+ 命令，含 `bt`、`ls`、`wget` …）虽然注册为
  `first/user/wm.c` 的 `g_app[8]`，但已无任何菜单/快捷键打开它（唯一调用 `terminal_run()` 的
  `screen_main()` 没有调用点）。因此 **`bt` / Better terminal 目前无法从桌面进入**。
- `first/tools/tests/test_terminal_app.py` 的若干断言与当前代码不一致（仍期望 `NAPP = 10`、
  期望 `wm.c` 的 `ACT_TERMINAL` 分支调用 `terminal_open()`），因此
  `python -m pytest first/tools/tests` 预计会在该文件失败。
- 图形安装器写盘路径**未接线**（`install_image` / `install_inc.inc` 缺失，同上表）。
- `first/run-vmware.ps1` 仍在找 `first/output/vmware/FSOS.vmx`，而当前实际产物是
  `first/output/Auto/FSOS_UEFI.vmx`（该脚本未在本次整理范围内修改）。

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

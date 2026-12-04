# FSOS 修复日志 (FIXES.md)

> 本文件记录针对 `PROJECT_ANALYSIS.md` 所列问题的全部修复。
>
> ## 验证状态（2026-11-22 更新）
>
> **历史状态**：本次修复期间 `pwsh` 工具在本环境持续无法启动
> （`STATUS_DLL_INIT_FAILED`，退出码 3221225794），工作区当时也没有 `.git`；
> 因此修复本身是静态审阅下的外科式修改，下文每条改动文件/位置/理由仍有效。
>
> **当前状态（已覆盖上述限制）**：
> - `fsos.py build` **PASS**；`fsos.py verify` **PASS**（`FSOS_BOOT_OK`）
> - 全量 **1264 项 unittest 全绿**（1 项跳过，2026-11-22 实测）
> - 工作区已纳入 git（但大量改动仍未提交，见根 README）
> - **仍未验证**：UEFI / VMware / 实体硬件 / ISO 引导 / 图形安装器写盘
>
> 第 4 节的验证清单中，"编译/测试/BIOS 启动"三项已由上述实测完成；
> 其余平台相关项仍需对应环境验收。
> **文档角色**：本文件是修复记录；当前事实的权威来源是根 `README.md` 第五节。

---

## 1. 变更清单

### 1.1 构建与打包（P0）

| # | 文件:位置 | 改动 | 理由 |
|---|-----------|------|------|
| B1 | `first/tools/build_iso.py:68` | 裸 `"nasm"` → `inject.facts.tools.get("nasm") or "nasm"` | 与构建链其余部分一致，走工具发现而非依赖 PATH 裸名 |
| B2 | `first/tools/build_iso.py:72` | `-d KERNEL_SECTORS=` → `-d KERNEL_SECT=` | **ISO 引导加载器只读 1 个扇区内核**的根因：`boot/iso_boot.asm` 读取的宏名是 `KERNEL_SECT`（缺省 1），注入名不匹配导致缺省值生效。旧脚本 `patch_iso_boot.py:35` 用的是正确名字，属 Python 化回归 |
| B3 | `first/tools/fsos.py:235-270` | 重写 `cmd_pack` 的目标推导 | **`pack --vmdk` 曾是静默空操作且返回 0**：三个 `if` 条件在只传 `--vmdk` 时全为假。现 `--vmdk` 隐式启用 UEFI 打包（当前唯一产出 vmdk 的组件）并打印说明；不可达的"无目标"分支改为明确失败。无参数时仍默认打 ISO（保持原语义） |
| B4 | `first/tools/fsos.py:302-310` | 为 `pack` 各选项补 `help` | 让"`--vmdk` 由 UEFI 组件产出"这一事实在 `--help` 中可见 |
| B5 | `first/tools/build_config.py:38-52` | 新增 `sandbox_define(enabled)` | **`FSOS_SANDBOX_ENABLED` 过去只在 CMake（自述仅供 IDE）中定义，交付构建从不传 `-D`**，宏恒由 `sandbox.h` 的 `#ifndef` 兜底为 1，规格的构建期验收条件无法成立 |
| B6 | `first/tools/build_config.py:82-84` | `BuildConfig.sandbox_define` 静态方法 | 供构建驱动统一取值 |
| B7 | `first/tools/kernel_build.py:113-119` | `BuildContext` 增加 `sandbox=True` 参数 | 承载沙盒开关 |
| B8 | `first/tools/kernel_build.py:134-141` | `compile_flags()` 追加 `-DFSOS_SANDBOX_ENABLED=0/1` | 使开关真正生效（见 B5） |
| B9 | `first/tools/fsos.py:290-292` | 新增 `build --no-sandbox` | 提供关闭沙盒的正式入口 |
| B10 | `first/tools/fsos.py:97-98` | 把 `sandbox` 传入 `BuildContext` | 串联 B7/B9 |
| B11 | `first/tools/kernel_build.py:437-441` | loader.asm 汇编追加 `-d SYSCONF_LBA=<layout.LBA_SYSCONF>` | **显示分辨率偏好从错误 LBA 读取**的根因：数据区 6000→7000 迁移时漏改引导加载器里的字面量 6020（详见 B14），改由 `layout.h` 单点注入，杜绝再次漂移 |
| B12 | `first/tools/kernel_build.py:444-447` | 新增 loader.bin 体积守卫 | 过去 loader.bin 超长会在拼装镜像时被 `ljust/[:n]` **静默截断**，丢失的尾部无人察觉 |
| B13 | `first/CMakeLists.txt:20-27` | `include_directories` 加入 `platform` | **IDE/CMake 构建必然链接失败**：`user/sandbox_*.c` 引用只在 `platform/` 中定义的符号（`permission_check` / `platform_save_file` / `host_get_platform` 等），而 glob 不含该目录；`kernel_build.py` 侧一直包含它 |
| B14 | `first/CMakeLists.txt:44-56` | `KERNEL_C_SRCS` glob 加入 `platform/*.c`，并写明必须包含的理由 | 同 B13 |
| B15 | `first/layout.h:56-59` | `KERNEL_MAX_SECTORS` 注释 `3791` → `6991` 并说明历史由来 | 注释与算式（`7000-9`）不符；`build_config.py` 用的是正确的 6991 |
| B16 | `first/tools/kernel_build.py:226-236` | 为 `--allow-multiple-definition` 写明存留理由 | 该标志会静默掩盖重复定义；写明它因 MicroPython `string0.c` 而必须保留，避免后人误删或误以为安全 |

### 1.2 内核：日志与看门狗（本次分析中未被任何子系统覆盖的部分）

| # | 文件:位置 | 改动 | 理由 |
|---|-----------|------|------|
| K1 | `first/kernel/core/syslog.c:87-90` | 日志级别索引前做范围校验（越界回落 `SYSLOG_INFO`） | `lv[g_log[slot].level]` 用**未校验的存储值**索引 5 元素表；level 属可被外部写入的数据，越界会把相邻内存当字符串指针解引用 |
| K2 | `first/kernel/core/syslog.c:78-101` | `syslog_flush()` 由"每行一次 `vfs_write`"改为分块批量写 | `vfs_write` 每次都要读回并重写整个文件，256 行即 O(n²) 次全文件重写；而该函数由看门狗**每秒**调用一次 |
| K3 | `first/kernel/core/syslog.c:103-110` | `kpanic()` 改为 `for(;;) cli; hlt` | 单次 `hlt` 会被 NMI/SMI 唤醒，随后执行原末尾的 `for(;;)` **空转**（发热且不再停机）。刻意**不**在 panic 路径调用 `syslog_flush()`：致命错误可能正来自 VFS/堆，再进入这些子系统会以二次故障取代停机 |
| K4 | `first/kernel/core/watchdog.c:37-45` | 停滞日志措辞改为 "report only, no auto-recovery" | 原措辞 "attempting soft recovery" 描述了一个不存在的行为 |
| K5 | `first/kernel/core/watchdog.c:51-55` | 任务超时日志措辞改为 "timer reset, task not restarted" | 原措辞 "(recovering)" 会让人以为任务被重启，实际只是重置计时抑制刷屏 |

### 1.3 内核：重复符号与文档失实

| # | 文件:位置 | 改动 | 理由 |
|---|-----------|------|------|
| K6 | `first/kernel/core/kstring.c:9-20` | 删除本文件的 `strlen` / `strcmp`，并写明符号归属 | `kstring.c` 与 `string.c` **各自定义** `strlen`/`strcmp`/`memcmp`，且两者 `strcmp` 对 NULL 实参行为**不一致**（`string.c` 容忍返回 1，`kstring.c` 直接解引用）。链接器靠 `--allow-multiple-definition` 静默挑一个，挑中哪个取决于顺序 |
| K7 | `first/kernel/core/kstring.c:38-46` | 删除本文件的 `memcmp` | 同 K6 |
| K8 | `first/kernel/core/string.c:1-37` | 明确本文件为 `memset/memcpy/memmove/memcmp/strlen/strcmp` 的**唯一**实现；新增 `memmove` 强定义 | 归位消除歧义；`memmove` 过去只有 `cxx_runtime.cpp` 的 weak 版本，语义归属不明确 |
| K9 | `first/kernel/core/crypto.h:1-25` | 补充"安全属性说明"：全零固定 IV 导致确定性加密、无 MAC（可延性）、非 KDF、无法验证口令正确性、默认关闭 | 原注释称 "CBC, IV=0" 但未说明其后果；本项目其余文档存在"声明的能力高于实现"的模式，此处改为如实描述 |
| K10 | `first/kernel/core/crypto.h:27-30` | 明确 `out >= inlen + 8` 是**调用方必须自行保证**的硬约束（接口无 out 容量参数，无法内部校验） | 原描述读起来像已校验 |
| K11 | `first/kernel/core/config.c:88-93` | `config_set` 增加 NULL 参数防御 + 键/值截断告警 | `k_strncpy` 静默截断（键 31 / 值 63），调用方会以为写入成功；NULL 会在 `k_strcmp`/`k_strncpy` 中崩溃 |
| K12 | `first/user/window.c:138-142` | 为"命中测试用最终几何、绘制用插值几何"补充说明 | 二者不一致看似 bug，实为有意选择（动画仅约 150ms，命中区若随动画缩放会更难点中）。改为明确记录设计意图，并注明若将来要改，必须同时把标题栏按钮位置也改为插值，否则会引入新的不一致 |
| K13 | `first/kernel/core/gdt.c` + `gdt.h` | 新增 8KB IST1 专用栈，`gdt_init()` 填入 `g_tss.ist[0]`；导出 `gdt_set_ist`/`gdt_get_ist` | **#DF/NMI 原本没有独立栈**：内核栈一旦损坏（栈溢出/坏 rsp），#DF 会在同一个坏栈上再次压栈 → 再次异常 → 三连故障重启，现场全丢。栈结构已核对：`tss_t.ist[7]` 位于偏移 36、TSS 共 104 字节，与 Intel 手册一致 |
| K14 | `first/kernel/drivers/idt.c:53-97` | `idt_set_gate` 拆出 `idt_set_gate_ist(...,ist)`；`idt_init` 中仅对向量 8(#DF) 与 2(NMI) 传 `ist=1`，且**先检查 `gdt_get_ist(0)!=0`** | 完成 K13 的另一半。D 批次刻意只改了一半并上报——因为**只改一处会立即三连故障**（`g_tss.ist[]` 被清零时把门里的 ist 置 1，异常会带 rsp=0 跳转）。`lidt` 在所有门配置完成后才执行 |
| K15 | `first/kernel/drivers/serial.h:16-20` | 新增 `serial_debug_puts()` 内联 | 我在 K14 里用了 `serial_debug_puts`，但该头文件只声明了 `serial_debug_putc` —— 会导致隐式声明/未定义符号。**属于本次盲改中我自己引入又自查发现的问题** |
| K16 | `first/UI_FIRST_PRINCIPLES_V26.md`、`first/kernel/core/paging.h:18-27` | 两处陈旧文档更正 | V26 第 5 条仍写 RSDP 复制到 `0x6500`（已改 `0x6800` 并加勘误）；`paging.h` 原称"512MB–3GB 为 user"，实际三条引导路径只有 512MB–1GB 带 US 位，1GB–3GB 是解释器模块窗口（supervisor）。已按真实布局重写，并说明 `USER_SPACE_*` 是"内核认可范围"而非"页表已标 US 的范围" |
| K17 | `first/user/launcher.c:27-56,117-119,188-205` | 统一 Spotlight 结果集 + 修正方向键编码 | **两个真实可用性缺陷**（E 批次发现但未修，见其报告）：<br>① `refresh_results()` 按 `(!open \|\| !minimized)` 过滤，而 `draw_spotlight()` 与回车分支各自**按搜索前缀重新枚举**，三套枚举顺序不同 ⇒ **高亮行与回车实际启动的应用可能不是同一个**。现改为共享 `g_results[]`（容量即 `NAPP`，不可能溢出）<br>② 方向键判断写成 `key == 0x48 / 0x50`（ASCII `'H'`/`'P'`）并测试一个无关修饰位，而真实扩展码是 `KEY_UP=0x1100`/`KEY_DOWN=0x1101` ⇒ **上下选择完全失效，且按 H/P 会移动选择**。已改用 `KEY_UP/KEY_DOWN/KEY_ENTER/KEY_ESC/KEY_BS`<br>顺带删除未使用且有告警的 `app_names[NAPP]` |
| K18 | `first/user/installer.c:26-38,495-513`、`installer.h` | 把 `install_image` / `install_image_size` 声明为 **weak**，并在 `installer_run()` 开头加"载荷缺失 ⇒ 串口+屏幕明确报错并停机"的守卫 | **本次发现的最严重缺陷（构建阻塞级，非本次改动引入）**。这两个符号只由 `boot/install_payload.asm` 提供，而：**没有任何构建脚本汇编该文件**（已检索全部 `*.py`/`*.ps1`/CMake）、工作区**不存在**它 `%include` 的 `install_inc.inc`（`glob **/install_*.inc` 无结果）、`linker.ld` 也**没有** `PROVIDE`（仅有 `__kernel_end`）。而 `installer.c` 确定被编译（`kernel_build.py` 与 `CMakeLists.txt` 都 glob `user/*.c`）。⇒ 普通 `extern` 声明会让内核以 **`undefined reference to 'install_image'` 链接失败**，且与是否调用安装器无关。<br>改为 weak 后：缺失时取 NULL/0，由守卫报错。守卫**刻意不 `return`** —— `installer_run()` 的契约是"永不返回"（装完或取消都 `reboot()`，`:513` 的 `for(;;)` 无法正常退出），若 return，`kernel.c` 会继续打印 `system installed, continue boot` 并启动一个**未安装**的系统，把缺失的载荷伪装成安装成功。<br>根本矛盾：`image.img` 现在是 **4GB 稀疏镜像**，无法再整体 `incbin` 进内核（旧实现嵌的是 1.44MB 软盘镜像）—— 这正是该路径被遗留的原因。 |
| K19 | `first/tools/build_config.py:46-64,86-96` | 补齐 G 批次需要的工具名表：`AR_NAMES`/`NM_NAMES`/`MAKE_NAMES`/`OBJDUMP_NAMES`/`QEMU_IMG_NAMES`（并在 `BuildConfig` 上暴露） | G 按要求未改 `build_config.py`，而是在 `env_report.py` 里放了本地兜底表。补齐后 `checkenv` 的候选表与构建驱动同源，避免再次出现"两处清单" |

### 1.4 跨文件待同步项

| 项 | 状态 |
|----|------|
| `first/kernel/core/power.c:16` 的 `ACPI_RSDP_ADDR 0x6500` 与 `first/boot/uefi/efi.h` 的 RSDP 暂存地址必须一致 | **待办**：D 批次负责把 RSDP 从与 BIOS VBE 模式表冲突的 `0x6500` 挪走，`power.c` 由我负责同步。D 完成后必须核对这两个值相等，否则 UEFI 路径的软关机/重启会退化为 BIOS 扫描（功能尚存但失去"优先使用固件权威副本"的意图） |
| `first/kernel/core/gdt.c` 的 TSS IST 指针 | **未改**：为 #DF/NMI 配置 IST 需要同时改 `gdt.c`（TSS）与 `idt.c`（门描述符），属跨文件结构性改动，风险高于收益，本次仅记录 |
| `first/tools/build_userland.py` 与 `fsos.py` 的 `FSOS_SKIP_USERLAND` | G 批次使其跨平台；需在验证时确认 Linux/macOS 上 `build` 不再依赖该环境变量 |

### 1.5 由并行修复批次负责的部分

以下改动由 6 个并行批次完成，明细见第 2 节：
- **A 内存子系统**：`pmm` 真实帧分配器、`paging_clone_*` 修正、`kheap` 记账对称性、`elf` 边界与共享页
- **B 系统调用与 VFS**：新增 `uaccess.c/h`（`copy_from_user`/`copy_to_user`/`strnlen_user`）并应用于全部取指针的系统调用、`SYS_SPAWN`/`SYS_WAIT`/`SYS_BRK`、`ramfs`/`vfs`/`perm`/`user`/`proc`
- **C 沙盒与更新器**：`sandbox_init` 惰性接线、`sandbox_test_run` 停止伪造 HARMLESS、`permission_check` 真实判定、`updater_verify` 失败闭合、`vm.c` 量纲错误
- **D 引导与显示**：`loader.asm` 的 `SYSCONF_LBA`、ISO 显示状态确定化、GOP 后台缓冲 NULL 检查、误导性日志、`0x6420`/`0x6500` 地址冲突、三条路径页权限一致性、`font8x8.h` 位序注释
- **E 用户态应用**：`legacy_compat.c` 符号冲突（删除）、`browser.c` 650KB `.bss`、`rtc_update` 每帧两次、新手提示不可达、`python` 命令空操作、两个编辑器文件上限 4× 分歧
- **F pt 终端与 MicroPython 端口**：`bundle_pt.py` 导入剥离正则、`%` 格式化崩溃、REPL 不可达、词法分析器每模块泄漏 16KB
- **G 工具链与文档**：`validate_uefi_disk.py` 常量过期、`env_report.py` 覆盖面、`build_userland.py` 跨平台、`test_pt.py` 强依赖、硬编码路径、`requirements.txt`、`.gitignore`、根 README、`first/README.md` 重写、`MEMORY.md` 更正

---

## 2. 各批次报告

### 2.0 已由我逐条读代码复核确认落地的改动

以下不是"agent 声称"，而是我直接读文件核对过的（含 API 签名与调用方一致性）：

**A 内存子系统 — 部分完成**
- ✅ `first/kernel/core/pmm.c` **已重写为真实位图帧分配器**。要点：
  - `g_frame_bitmap`(128KB) + `g_frame_ref`(1MB，每帧引用计数) 在 `.bss`
  - `PMM_REF_RESERVED=0xFF` 哨兵表示"保留帧"
  - `pmm_init()` 保留：低端 1MB、内核镜像到 `__kernel_end`、MicroPython GC 堆窗口
    `0x1000000-0x1800000`、内核堆窗口、内核栈保留区、
    **`0x20000000-0x40000000`（因为 loader 把 512MB–1GB 恒等映射为 user，不能放进程私有帧）**、
    3–4GB MMIO。最后一条尤其正确 —— 说明作者理解了"恒等映射即共享内存"这一要害
  - `s_alloc_ceiling=0`（总量未知）时**拒绝分配**，正确化解了 `pmm_init` 早于 e820 总量读取的启动顺序问题
  - `pmm_alloc_frame()` 失败返回 0、永不返回帧 0、保持"返回零页"的既有契约
  - `pmm_retain_frame`/`pmm_free_frame` 对非本分配器交出的帧（`r==0`）直接忽略，兼容恒等映射页
  - `phys_mem_used_bytes()` 改为 `内核镜像 + 堆 + s_allocated`，修正了原先的重复计数
  - ⚠️ 复核过体积：新增约 1.13MB `.bss`，`__kernel_end` 约 5MB，远低于 MicroPython 堆起点 16MB，**不冲突**
- ✅ `paging.c`：`paging_map_2m` 已补 `irq_save`（FIX 4 ✓）；`paging_clone_full` 的 1024 页上限
  **已彻底移除**（FIX 3；A 的做法是让 `clone_table` 在整棵地址空间上逐页复制 `PG_USER|PG_OWNED`
  叶子，从而在结构上消灭了上限，`clone_full` 收敛为 `clone_kernel` 的别名 —— 我已确认此偏离是正确的，
  见 2.4）；`paging_clone_kernel` 的叶子帧共享已改为**复制**（FIX 2）
- ⚠️→✅ `kheap.c`：**我原先转述的"记账漂移"前提经复核为误**。A 拒绝按错误前提改动，并给出证明；
  我独立复核 `place()` 后确认 A 正确（详见 2.4）。实际改动:把对称性写成显式注释 + 收紧 `realloc`
  的拷贝上界（`old - DSIZE` → 可证明的 `old - DSIZE*2`）

**B 系统调用与 VFS — 已完成（详见 2.4 与 2.5）**
- ✅ 新增 `first/kernel/core/uaccess.{h,c}`，我逐行复核并对照真实头文件确认可编译：
  - `paging_query(uint64_t,uint64_t*)` 返回 `int64_t`（-1=未映射）— 调用处 `if (paging_query(v,&flags) < 0) return 0;` ✓
  - `PG_PRESENT`(0x001)/`PG_USER`(0x004)/`USER_SPACE_START`/`USER_SPACE_END` 均存在于 `paging.h` ✓
  - 区间校验含溢出回绕检查、半开区间、逐页 present+user 检查
  - `uaccess.h` **如实声明了局限**：`paging_query` 只回吐低 12 位、不区分读写方向、
    CR0.WP 未置位、TOCTOU 窗口（单核 + SFMASK 关中断故不构成实际问题）
- ✅ `syscall.c:13` 已 `#include "uaccess.h"`，并有 `SYS_*_MAX` 一族"先夹住再校验"的上限常量
  （`SYS_WRITE_MAX 1MB` / `SYS_WAIT_MAX_MS 10s` / `SYS_SPAWN_NAME` / `SYS_GUI_*`）
- ⚠️ `strnlen_user` 目前**逐字节**调用 `range_ok`（每字符一次页表遍历，4KB 字符串≈4096 次）。
  正确性没问题，但属性能问题 —— 已列为收尾优化项（跨页才重校验）

**C 沙盒与更新器 — 基本完成，质量确认**
- ✅ `sandbox_core.c`：新增 `g_inited` + 惰性自举，`sandbox_is_available()` 首次调用即
  `sandbox_init()`；`sandbox_init()` 也做成幂等（`:52` 直接 return 1）。解决了"全树无人调用
  `sandbox_init()` 导致子系统永远死亡"的问题
- ✅ `sandbox_runner.c` **彻底重写，不再伪造结论**：
  - 删除了 `code = (const uint8_t*)pkg->path` 这种"把路径字符串当字节码"的假测试
  - 默认变为 `complete=0` / `verdict=SANDBOX_VERDICT_INCOMPLETE` / `risk_level="unknown"`
    —— 不再预设 HARMLESS（安全方向正确）
  - 改为**真实读取包文件字节**（`vfs_open`+`vfs_read`）做静态特征扫描（`http://`、`exec`、
    `/bin/sh`、`/etc/passwd`、`/dev/sd`、`/boot` 等），逐条产出行为事件
  - 读不到文件时显式产出 `static:package unreadable` 事件并注释"绝不能当成检查通过"
  - `duration_sec` 改为 0，不再伪造"测试耗时"
- ✅ `sandbox_core.c` 决策层经核对：`TIMEOUT/FAILED/INCOMPLETE` → 走 HARMFUL?DENY:CONFIRM
  （`:152-159`）；只有 `HARMLESS` 才可能 `ALLOW`（`:178-186`）；`SUSPICIOUS`→`CONFIRM`（`:193-195`）。
  **INCOMPLETE 在任何路径下都不会变成 ALLOW**
- ✅ `permission.c` **改为真实且失败闭合**：`perm_role()` 取自 `kernel/core/perm.h`，
  身份未知一律返回 0 拒绝；`PERM_ADMIN/INSTALL/UNINSTALL` → `perm_is_admin_role()`；
  未知权限类型 → 0。已核对 `perm_role()`/`ROLE_NORMAL|ROLE_ADMIN|ROLE_ROOT` 确实存在于 `perm.h`/`user.h` ✓
- ✅ `sandbox_bypass.c` 删除了硬编码 `"admin"`，改为调用真实账户库：
  `user_session()`→`user_get()`→`user_verify()`，遍历 `user_count()` 找管理员。
  已核对这些函数与 `UserRec.role` 确实都声明在 `user.h` ✓

**D 引导与显示 — 大量落地，质量很高**
- ✅ `loader.asm`：`6020` 字面量改为 `SYSCONF_LBA`，带 `%ifndef` 默认 7020，
  与我给 `kernel_build.py` 加的 `-d SYSCONF_LBA=<layout.LBA_SYSCONF>` **接口已核对一致**
- ✅ `efi.h`：RSDP 副本从与 BIOS VBE 模式表（0x6500/0x6600）冲突的地址挪到 **0x6800**，
  论证了 0x6800 位于已登记的空闲缝隙
- ✅ `efi.h`：`gop_info_t` 的 `acpi_rsdp` 从 +32（正好压 `0x6420` 的 e820 总量）挪到 +40，
  并新增 `reserved` 占位 + **4 条 `_Static_assert` 锁定偏移与大小**（含 `sizeof==48`）
- ✅ `gfx.c`：`gfx_setup_backbuffer` 失败时保持 `g_back==NULL` 供调用方检测；
  mode13h 与 GOP 两条路径都加了 NULL 检查，无可用显示路径时打印 FATAL 并停机
  （而不是在首次绘制时 NULL 解引用）；删除了那句撒谎的 `font_scale=0x2` 日志
- ✅ `power.c:16`（**我同步的**）：`ACPI_RSDP_ADDR` 0x6500 → 0x6800，与 `efi.h` 对齐，
  并写明"必须与 boot/uefi/efi.h 一致"及不一致时的退化后果

**E 用户态应用 — 多项落地，质量确认**
- ✅ `legacy_compat.c`/`.h` 与 `gui.c` 的符号冲突已消除（两个文件都改为说明性占位，
  不再定义任何冲突符号，仅留一个无冲突的占位 typedef）；全仓已无 `legacy_compat.h` 引用
- ✅ `shell.c:80-82` 删除了每帧第二次 `rtc_update()`，`wm.c:1162` 成为唯一调用点
- ✅ `wm.c:719-722` 新手提示真正装载：`g_tip_visible=1; g_tip_until=get_ticks()+8000u;`
  （此前 `g_tip_until` 从未被赋未来值，功能不可达）
- ✅ `wm.c:1104-1106` 到期判断改为**回绕安全**写法 `(int32_t)(get_ticks()-g_tip_until) >= 0`，
  并注释警告"不要改写成 now >= g_tip_until"

**F pt 终端与 MicroPython 端口 — 部分落地**
- ✅ `bundle_pt.py:72` 的导入剥离正则去掉了 `^\s*`（改为 `^(?:from\s+(?:core|pkg|kernel|host)\b|`），
  不再误删函数体内的导入 —— 这是 `theme` 命令崩溃的根因

**G 工具链与文档 — 部分落地**
- ✅ `validate_uefi_disk.py` 不再硬编码常量：`ESP_START/ESP_SECTORS` 取自 `make_uefi_disk`
  （唯一来源），`PERSIST_LBA_START/END` 取自 `layout_parse.load_layout()` 的
  `LBA_USER_SB` 与 `LBA_FS_DATA+FS_DATA_SECS-1`，并新增**两源一致性断言**（`:54-58`），
  以及指向 `requirements.txt` 的 pyfatfs 缺失提示
- ⏳ 根 `README.md` 与 `requirements.txt` **尚未创建**

### 2.2 已完成批次（收到完整报告并已抽样复核）

**C 沙盒 / 更新器 / platform —— 完成**
- `sandbox_core.c`：`g_inited` + `sandbox_ensure_init()` 惰性自举（幂等），`sandbox_is_available()`/`sandbox_admit()`
  改为走它 ⇒ 子系统首次使用即生效；`sandbox_init()` 重复调用不再清空信任列表/审计环
- `sandbox_core.c` **额外自查发现的真实缺陷**：`char risk[8]` 接收 judge 按 16 字节契约写出的
  `"critical"` ⇒ 1 字节栈溢出。已改为 `risk[16]` 并做保守初始化（防 judge 提前返回留下未初始化值）
- `sandbox_runner.c`：默认 `INCOMPLETE`/`complete=0`；真实读取包文件前 4KB 做 10 条特征扫描；
  `sandbox_vfs_ready()`（`config_count()>0` ⇒ `vfs_init` 已跑）防止准入路径在 VFS 初始化前调用 `vfs_*` 而 panic
- `updater.c`：`updater_verify` 恒 −1；`check_version`/`download`/`backup`/`rollback` 均 −1 且不再伪造进度；
  `updater_install` 对 **DENY 与 CONFIRM 都返回 −1**（原先 CONFIRM 被当作"降级安装"直落到成功 = 静默放行）；
  `updater_run` 变为真实阶段机，首个失败阶段即停，不再伪造 `STAGE_DONE`
- `uninstaller.c`：两个入口都返回 −1 并说明理由（无已安装软件登记表 ⇒ 无法确定删除目标）
- `vm.c`：内存限制改为"栈槽数 vs 策略推导的槽上限"、磁盘改为"字节 vs 字节"（原为 MB×1024 = KB）；
  `g_vm_row` 的硬编码 56 行改为按 `gfx_height()` 推导；空 `case 0x0A` 删除并返回明确错误，`vm.h` 不再自称安全沙盒
- `platform.c`：`platform_notify()`（经 `syslog` + 串口，message 作为数据而非格式串，无 % 注入）
  与 `platform_get_env()`（`config_get`）**真正实现**；其余仍为显式 −1 并在头文件如实说明；
  `path.h` 中"`path_normalize()` 会解析 `.`/`..`"的虚假声明已更正

**D 引导 / 显示（10 项）—— 完成**
- 除 2.0 已列各项外：`boot.asm` 的 `ext_ok` 现在真正参与 LBA/CHS 决策（**行为变更**：硬盘 + AH=0x41 探测
  失败时直接走 CHS，跳过注定失败的 AH=0x42 尝试；LBA 1 的 CHS 是安全的）；
  三条路径的 `KERNEL_ENTRY` 缺省值统一为 `0x100020`
- D 额外补充的正确性修正：`iso_boot.asm` 同时清零 `0x6420/0x6424`（e820 总量槽）与 `0x6600`（模式计数）；
  `main.c` 显式写 `gi->reserved = 0` —— 这一条很关键：把 `acpi_rsdp` 从 +32 挪走后，该槽会残留固件数据，
  而 `kernel.c:136-140` 会无条件把它当作物理内存总量；`gfx_init_mode13()` 补 `g_font_scale = 1`
- ⚠️ **D 的诚实声明（必须保留）**：三条路径页权限已一致，但**这并不能解释**
  `first/output/Auto/vmware-uefi-serial.log:131` 的 `EXCEPTION #0x0D ... eip=0x1002CA cs=0x08` ——
  该异常发生在 **ring0**（内核 CS），而 ring3 触碰 supervisor 页应为 `#PF` 且走 `RING3 FAULT` 路径。
  **不要声称 UEFI 的 #GP 已因此修复**，它仍需在 `kernel/core` 的 iretq/sysret 路径单独定位



B 批次在编辑 `syscall.c` 期间报告"文件在我脚下被改动"，称出现了竞争模块
`first/kernel/core/usercopy.{h,c}`（定义 `user_range_ok`/`copy_from_user`/`copy_to_user`/`copy_str_from_user`，
签名与 `uaccess.*` 不同）。

**我的核实结论**：`glob` 显示 `usercopy.*` **在磁盘上不存在**；全仓 `grep usercopy` **零匹配**；
`syscall.c:13` 当前是正确的 `#include "uaccess.h"`。因此**不存在重复符号，无需仲裁**。
已明确指示 B：`uaccess.*` 为唯一实现，**不得**改为 `static inline`，**不得**创建任何
`usercopy.*`，也**不得**把 `"../userland/fsos_gui.h"` 加回来（`kernel/core/` 不应依赖 `first/userland/`）。

**风险提示**：本项目记忆文件记载 `E:\project\clion\project_system` 是 Claude/GPT/DeepSeek 等
多 agent 共享工作区（`output\Auto` 属另一 agent）。上述现象最可能是外部 agent 的瞬时写入。
因此**最终验收必须以磁盘实际内容为准，不能只信批次报告** —— 我已对上述每一项都做了直接文件核对。

---

### 2.3 跨批次交互（A 批次中期报告暴露的两个重要问题）

**① PMM 重写会破坏宿主测试 `first/tools/tests/test_memory_lifecycle.py`**
该测试 `#include` 了 `kheap.c` + `pmm.c` + `paging.c` 并在宿主进程里跑。换成真实位图 PMM 后有三处必然失败：
- 它从不调用 `pmm_set_phys_total()`，而新 PMM 在总量未知（ceiling==0）时**按设计拒绝分配** ⇒ `assert(pa)` 失败
- 即使设了总量，`pmm_alloc_frame()` 现在返回**真实低端物理地址**（首个空闲帧 ≈ `__kernel_end` ≈ 5MB），
  而测试会解引用这些地址（PMM 要清零帧、`clone_table` 要按物理地址拷 4096 字节）⇒ 宿主进程里是未映射地址 ⇒ SIGSEGV
- `assert(pmm_allocated_bytes() == frames + 4*PMM_PAGE)` 应为 **`+5`**：`paging_clone_kernel` 现在**复制**私有 4KB 用户页
  （FIX 2），测试在 `USER_CODE_BASE` 映射的那一页会被复制成额外一帧并存活

⇒ **已转交 G 批次处理**（`first/tools/` 归 G）。要求：显式跳过或改造"解引用帧内容"的部分并写明原因
（真实 PMM 交出的是宿主进程无法映射的物理地址），而不是让它崩溃；同时修正第 3 处期望值。
`test_kernel_runtime_contracts.py` 不受影响 —— A 刻意没有给 `elf.c` 增加新的外部符号。

**我另行核查了宿主测试套件的整体影响面（`grep` 全部 `test_*.py`）——只有上面这一个会坏：**

| 测试 | 是否受影响 | 依据 |
|------|-----------|------|
| `test_memory_lifecycle.py` | ❌ **会失败** | 唯一 `#include` 真实 `pmm.c` 的测试；`:87`/`:95` 都 `assert(pmm_alloc_frame())` |
| `test_kernel_runtime_contracts.py:54` | ✅ 不受影响 | 自带 `pmm_alloc_frame(){return 0;}` 桩 |
| `test_module_loader.py:51` | ✅ 不受影响 | 自带 pmm 桩（返回 `frames*4096`） |
| `test_gui_framework.py:84`、`test_icon_design.py:25` | ✅ 不受影响 | 自带 `gfx_scale(){return 1;}` 桩，与 gfx.c 改动无关 |
| `test_sandbox_security.py:36` | ✅ 不会失败，但**保真度下降** | 它用自己 `static permission_check(...){return 1;}` 的桩头文件编译 `sandbox_*.c`，因此与 C 批次改成的真实判定不再一致 —— 该测试**结构上无法发现**权限缺陷。建议后续让桩改为可注入的角色/返回值 |
| 任何断言 `idt_set_gate` 签名 / TSS `.ist` 的测试 | ✅ 不存在 | 全套测试中无 `idt_set_gate`/`.ist` 匹配 |

**② UEFI/ISO 路径上 e820 总量槽被置 0，与"总量未知则拒绝分配"的 PMM 组合会让用户态无帧可用**
D 批次为消除"固件残留被当作内存总量"的风险，让 `main.c` 写 `reserved = 0`（即 `0x6420`），
`iso_boot.asm` 也清零该槽；而 `kernel.c` 原本只在探测值 `>= 64MB` 时才调用 `pmm_set_phys_total()`。
两者叠加 ⇒ 这两条路径上 PMM 永远拒绝分配 ⇒ ring3 程序起不来。

A 因此在 `kernel.c` 追加了一处改动：探测值 `< 64MB` 时**回退到文档化的 256MB 默认值**，并**总是**调用
`pmm_set_phys_total()`。这是保守方向（少报内存只会减少可用帧，不会交出不存在内存）：
256MB 客户机上实际可用帧只有 `[__kernel_end≈5.5MB, 16MB)` ≈ 10MB / 约 2600 帧
（1024MB 客户机另有 `[464MB,512MB)`），因为 MicroPython GC 堆窗口、内核堆窗口、
512MB–1GB 恒等映射窗口、3–4GB MMIO 都已被保留。

> **建议的彻底做法（本次未做，属功能增强而非缺陷修复）**：让 `iso_boot.asm` 在实模式/unreal 模式下执行
> int15h E820 查询、让 `boot/uefi/main.c` 用 GetMemoryMap 发布**真实**内存总量，而不是依赖 256MB 近似。
> 当前实现的后果：UEFI/ISO 启动时"物理内存总量"会显示为 256MB。

### 2.4 ⚠️ 被推翻的两个前提（请勿按旧前提"修复"）

我在分析阶段与派单中**转述了两个最终经复核为错误的前提**。两处都是执行者拒绝"照单执行"、给出反证后我独立复核确认的：

**① "`kheap` 记账不对称会持续向上漂移" —— 错误，不存在该缺陷。**
`place()` 在拆分时会把 `bp` 的头部改写为 `asize`：`kheap.c:99-111` 中 `:102` 是
`PUT(HDRP(bp), PACK(asize, 1))`，`:105-106` 只把**余块** `nb` 设为 `csize - asize`。
因此 `malloc_locked` 的 `g_used += GET_SIZE(HDRP(bp))` 读到的是**放置之后**的块大小
（拆分 ⇒ `asize`，未拆分 ⇒ `csize`），而 `free_locked` 用同一个字段做减法 ——
在"整块计费"口径下**本来就是对称的**，不会漂移。
A 拒绝按错误前提改动并给出分情形证明；我独立复核 `place()` 后确认 A 正确。
最终只做了两件事：把对称性显式写成注释，以及把 `realloc` 的拷贝上界从**无法证明**的
`old - DSIZE` 收紧到**可证明**的 `old - DSIZE * 2`（`asize = ALIGN_UP(req + 2*DSIZE, …) <= csize`
⇒ 调用方原始请求长度必然 `<= old - 32`，不会丢数据，且少拷 16 字节松弛区）。
残留：未拆分块仍可能多拷至多约 94 字节松弛 —— 彻底消除需要每块记录请求长度（要改头部布局，A 有意未动）。

**② "`mp_lexer_new_from_file` 每导入一个模块泄漏 16KB" —— 方向相反，错误。**
`py/reader.c:36` 的结构体注释与 `:53-54` 的实现写得很明确：
`free_len > 0` 时 reader 关闭会 `m_del(char, beg, free_len)` ——
**非零的 `free_len` 才是"交给 lexer 释放"**；传 `0` 是"调用方保留"，那才会泄漏。
而 `mp_entry.c:181` 传的 `FS_MAX_SIZE + 1` 恰好等于 `:167` 的 `m_malloc(FS_MAX_SIZE + 1)`，
且 `py/parse.c:1027` 注册、`:1377` 触发 `mp_lexer_free`，成功与异常两条路径都会释放。
F 因此**没有**改动该标志（若按旧前提改成 0，会**制造**每模块 16KB 的泄漏），只补了所有权契约注释。

> **教训（针对本次修复流程本身）**：这两条都源自分析阶段子代理的报告，被我**未经验证**就转述进修复派单。
> 两处都靠执行者拒绝盲从才没有引入新缺陷。因此验收时**必须以磁盘上的代码为准逐条复核结论**，
> 尤其是"某某会漂移 / 会泄漏"这类只有读实现细节才能证伪的判断 —— 它们比"文件不存在"之类的判断更危险。

### 2.5 其余批次的完成要点（报告已收到）

**B 系统调用 / VFS —— 完成**
`uaccess.*`（`strnlen_user` 已按我的建议改为**跨页才查页表**，O(len/4096) 次遍历）；`syscall.c` 全部取指针
系统调用接入校验（`SYS_WRITE` 现在返回**实际写出的字节数**并在首个 NUL 停止，不再谎报 `len`）；
`SYS_WAIT`/`wait4` 有 10s 上限并拒绝 `pid<=0`/自等待/未知 pid；**`SYS_SPAWN` 真正按名字从 ramfs 加载**
（它自己发现并修正了第一版"过早切回 CR3 会克隆父进程并释放 ELF 帧"的错误）；
`SYS_BRK` 支持收缩并真正 `paging_unmap_4k`；`ramfs` 的 **fd 表改为按进程**（`sched_current_pid()` 键控，
死 pid 槽位惰性回收）；`vfs` 补齐池耗尽 NULL 检查、`vfs_write` 传播失败、删除 `vfs_access` 的虚假强制声明；
`user.c` 实现了原先只有声明的 `user_find_admin()`/`user_verify_root()`；`proc.c` 删除全部 LCG 随机数，
改为实测系统级 CPU 占用。`linux.c` 另有 27 处用户指针审计 + `lseek` 的 fd 越界索引修复。

**F pt 终端 / MicroPython 端口 —— 完成**
导入剥离正则改为列首锚定（`theme` 崩溃根因）；`theme_cmd` 改为**完全不引用 `host.*` 名字**的
钩子式设计（不再依赖运行期 ImportError）；4 处 `%` 格式化改为字符串拼接；兼容性门禁用 `tokenize`
新增 `%` 检测（避免 `'100%'`、`n % 2` 之类误报）；`MP_MODE_REPL` 接入真实 `fsos_repl()`；
`mp_hal_set_interrupt_char` 实现了可达的那一半并**如实说明**为何 Ctrl-C 仍无法中断纯 Python 死循环
（`ROM_LEVEL_MINIMUM` 下 `MICROPY_KBD_EXCEPTION=0`，`mp_sched_keyboard_interrupt()` 根本没被编译）；
忙等 `nop` 改为 `sleep_ms()`；`krn_bridge.c` 用整词匹配替换前缀匹配。

> ⚠️ **F 的重要提示：`first/micropython/ports/fsos/gen_frozen_fsos.c` 未被手工修改**
> （它是约 200KB 的单行 `\xHH` blob，一个转义写错就会静默破坏内嵌 Python）。
> 它**必须在下次构建时重新生成**：完整构建会自动执行（`kernel_build.py:330-334` 调用
> `tools/bundle_pt.py --frozen`），手工则为 `python first/tools/bundle_pt.py --frozen`。
> `first/pyroot/bt.py`（bundle 产物）已手工同步，但同样建议重新生成以确认一致。

### 2.6 G 批次（工具链与文档）—— 完成

- `validate_uefi_disk.py` 常量改为从真源派生（`make_uefi_disk` 的 ESP；`layout_parse.load_layout()`
  的持久化区间），并**新增两条本来能抓住原缺陷的自检**：持久化区间与生成器一致、且落在 ESP 之内；
  另修正 `make_uefi_disk.py` 中可验证的陈旧注释（3800..4095 / 簇号 1722..2017 / ESP≤131105）
- `env_report.py` 补齐 `ar/nm/objcopy/make/objdump/qemu-img` 与 `pyfatfs/fs/Pillow/PySide6` 探测，
  含三平台安装提示与 JSON 输出。**退出码决定（我同意）**：只有核心工具链 + `ar/nm/objcopy/make`
  是阻塞项（exit 4）；`qemu-img` 与 pip 包报 MISSING 但**不**改退出码 —— 因为 CI 的 build 作业
  从不 pip install，把 pyfatfs 设为硬性要求会让三平台的 `checkenv` 全部失败（属回归）。
  若将来要硬性化，需同时在 `.github/workflows/ci.yml` 里加 `pip install -r requirements.txt`
- `build_userland.py` 改为走 `host_platform` 注入层（`inject.asm_fmt`/`asm_defs`/`ld_emu`/
  `link_freestanding`），MinGW 回退目录仅限 Windows ⇒ Linux/macOS 不再必须 `FSOS_SKIP_USERLAND`
- `sync_pt.py` 支持 `FSOS_PT_UPSTREAM`/`--src`；`test_pt.py` 第 4 节在外部目录缺失时**显式 skip** 而非失败
- `write_uefi_vmx.py` 经全仓检索确认无人引用 → 改为说明性存根；`verify_install.py` 路径改为
  基于 `__file__` + 环境变量覆盖，并**顺带修掉两个真实 bug**：`LBA_USER_REC` 未定义（NameError）、
  空白盘只建 2MB 而安装器要求在 `DISK_SECTORS-1`(=8388607) 写标记（且 `f.read()` 4GB）
- 8 个 PowerShell 转发壳的 Python 回退路径改为 PATH → `py` 启动器 → `%LOCALAPPDATA%`/`%ProgramFiles%`
  版本目录，不再绑定 `C:\Users\Administrator\...`
- 根 `.gitignore` 补 `*.ELF`、`first/micropython/ports/fsos/build/`、`first/output/*.png|*.py`、
  `.cache/`、`first/tools/_*.txt`，并把写错的 `first/python_terminal/` 改为 `python_terminal/`
- **`.codeartsdoer/.gitignore` 的裸 `*` 已移除**：现在只忽略 `.codebase/`、`temp/`、缓存，
  13 份规格文档纳入版本控制；根 `.gitignore` 改用 `.codebuddy/*` + `!.codebuddy/memory/**`
  （以及 `.workbuddy/` 同理），使记忆文档入库
- 新建根 `README.md`（含逐字引用 `REPAIR_NOTES.md:53` 的"已/未验证"状态表）；
  重写 `first/README.md`；`GUI_UPGRADE.md` 加历史警示横幅（正文未动）；
  `.codebuddy/memory/MEMORY.md` 更正 QEMU 结论并保留仍然有效的操作建议
- `test_memory_lifecycle.py` 重组为"宿主安全的簿记断言（始终运行）+ 触碰物理帧的断言
  （默认 `skipUnless(FSOS_HOST_PHYSICAL_FRAMES=1)`，理由写明：真实帧是宿主进程无法映射的物理地址）"；
  `--frames` 路径保留了 `pmm_set_phys_total()` 调用与 `frames + 5*PMM_PAGE` 期望值
- **G 核实的临时脚本情况**：45 个 `_*.py` 中 **44 个确认无任何引用**；
  **例外：`_verify_redraw.py` 被 `term_shot.py:7` 与 `vtest_shot.py:7` 导入**（那两个又无人引用）
  ⇒ 正确顺序是先删 `term_shot.py`/`vtest_shot.py`，再删 `_verify_redraw.py`。**本次未删除任何文件**
- **G 更正的数字**：`.codeartsdoer/specs/` 是 **13** 个目录而非 14（我已同步更正 `PROJECT_ANALYSIS.md`
  的 5 处，并把文档数 42 改为 40）

---

## 3. 已知未修复 / 有意保留

| 项 | 原因 |
|----|------|
| 明文密码存储 | 项目所有者明确决定（`crypto.h` 与 `REPAIR_NOTES.md:55` 均有记录），本次不引入哈希 |
| `-Wl,--allow-multiple-definition` 仍然保留 | 内核自有文件的重复定义已消除，但 MicroPython `shared/libc/string0.c` 的 libc 符号与内核自有实现仍会并存；只有把 MicroPython libc 符号条件排除后才能去掉该标志（已在 `kernel_build.py` 注明） |
| `g_scale > 1` 抗锯齿路径未启用 | 启用会改变整个桌面布局与坐标系，属功能性变更，无法在本环境验证。本次只修正了日志与注释使文档与代码一致 |
| `installer.c` 默认创建 guest 账户 | 已改为默认不勾选（见 E 批次），但账户体系本身未改 |
| `browser.c` 的 650KB `.bss` | 已缩减（见 E 批次），但未重写为动态分配 |
| UEFI / VMware / 实机启动 | **未验证**（`REPAIR_NOTES.md:53` 亦声明未验证）；本次未改变该状态 |
| 删除 `first_bak_20260920/`（1,516 文件）、45 个 `_*.py` 临时脚本 | **未执行删除**。工作区无版本控制，删除不可恢复。已完成 `.gitignore` 覆盖（G 批次），删除建议单独确认后执行 |
| `first/tools/tests/test_memory_lifecycle.py` | PMM 重写后必然失败（3 处，见 2.3①）。已转交 G 批次改造；若 G 未完成，验收前必须处理 |
| `first/tools/tests/test_terminal_app.py:12-18` | **预先存在**的测试/代码漂移：它断言 `wm.c` 的 `ACT_TERMINAL` 分支含 `terminal_open()`，但 `wm.c:490-494` 实际是 `kernel_spawn_userland("terminal")`。与本次改动无关，需另行对齐 |
| `updater_install` / `updater_run` / `uninstaller_*` 现在**总是返回失败** | C 批次有意的 fail-closed 选择：没有假成功。代价是更新/卸载功能实际不可用（安装体未实现）。若要"可用的更新器"，需要实现安装体本身，属功能开发 |
| 沙盒持久化仍仅内存 | `platform_save_file` 保持 −1。C 的理由充分：`sandbox_audit.c` 的调用语义是**追加**，而该 API 是截断式保存（会只剩最后一条）；且该文件族被 Python 测试以桩头文件编译，不能引入 VFS/追加依赖。策略/信任列表/审计的**磁盘加载**仍未实现，已在头文件如实标注 |
| 沙盒准入现在只会得到 CONFIRM 或 DENY | 与"不伪造测试结论"直接相关（runner 无能力证明 HARMLESS）。任何真正可 ALLOW 的路径都需要实现真实运行时测试能力 |
| `user_verify_root()` / `user_find_admin()` | `user.h:46-48` 有声明但**全树无定义**。C 批次刻意回避（会变成未定义符号）。B 批次负责实现或删除声明 |
| `editor.h:21,23` 重复声明 `editor_close()` | E 批次发现、未修（无害的重复声明） |
| 给 #DF/NMI 配置 IST1（K13/K14） | **已实现但无法编译验证**。若 `gdt_get_ist(0)` 判定逻辑失效而门里 ist 被置 1，异常会带 rsp=0 跳转 ⇒ 立即三连故障。这是本次风险最高的一处改动，验收时请优先确认串口出现 `[idt] #DF/NMI on IST1 (dedicated stack)` |
| UEFI 启动时的 `#GP`（`vmware-uefi-serial.log:131`）| **未被本次修复覆盖**。D 批次已诚实声明：该异常发生在 ring0（内核 CS=0x08），不是 ring3 碰 supervisor 页（那会是 #PF 并走 RING3 FAULT 路径）。页权限一致性是真缺陷且已修，但此 #GP 仍需在 `kernel/core` 的 iretq/sysret 路径单独定位 |
| **图形安装器仍然不可用** | K18 只解决了"链接失败"和"伪装成安装成功"两个问题。安装器要真正工作，需要构建链生成 `install_inc.inc` 并汇编 `boot/install_payload.asm`，同时解决"`image.img` 是 4GB 稀疏镜像、无法整体 `incbin` 进内核"的根本矛盾（旧实现嵌的是 1.44MB 软盘镜像）。**目前未安装的盘会停在"payload not embedded"提示并停机** —— 这是有意选择的诚实失败 |
| `first/tools/tests/test_terminal_app.py` 存在 ≥3 处与 HEAD 不符的断言 | G 核实：它期望 `ACT_TERMINAL` 分支里出现 `terminal_open();`/`wm_set_focus(ti);`（实际是 `kernel_spawn_userland("terminal")`），且期望 `#define NAPP 10`（`window.h` 为 17）。⇒ CI 的 `unit-tests` 作业（`pytest`）**应当失败**。属预先存在的测试/代码漂移，本次未改 |
| `first/run-vmware.ps1` 仍指向 `first/output/vmware/FSOS.vmx` + `image.vmdk` | 真实产物是 `first/output/Auto/FSOS_UEFI.vmx`。路径是相对路径，不属硬编码路径缺陷；已在两个 README 中说明，脚本未改 |
| `first/make_iso.py` 无法用于当前镜像 | 它断言输入恰为 1.44MB 软盘镜像，而 `image.img` 是 4GB 稀疏镜像。已文档化；正确入口是 `fsos.py pack --iso`（`build_iso.py`） |

---

## 4. 验证清单（必须在具备工具链的机器上执行）

按顺序执行，任何一步失败都应回到对应改动：

```powershell
# 0) 先建立版本控制安全网 —— 当前工作区没有 .git, 改动无法回滚
cd E:\project\clion\project_system
git init && git add -A && git commit -m "pre-fix baseline"

# 1) 工具链自检 (应覆盖 ar/nm/objcopy/make/qemu-img 与 pyfatfs/Pillow)
python first/tools/fsos.py checkenv

# 2) 全量构建 —— 这是本次所有改动最关键的验证
python first/tools/fsos.py build --arch x64 --clean
#    期望: kernel.exe / kernel.bin / kernel_clean.bin / boot.bin / loader.bin
#          / CINT.MOD / JVM.MOD / image.img 全部产出, 且产物校验 PASS
#    重点回归 1: B12 的 loader.bin 体积守卫不得触发 (即 loader.bin <= 4096B)
#    重点回归 2 (K18, 构建阻塞级): 链接期不得出现
#        "undefined reference to `install_image'"
#        "undefined reference to `install_image_size'"
#      若出现, 说明 installer.c 的 weak 声明没生效 (或被改回了普通 extern)。
#      另可用 nm 确认: nm first/output/kernel.exe | grep install_image 应显示为
#      weak (W/V) 或根本不出现, 而不是 U (undefined)。

# 3) 沙盒开关两侧都要能构建 (B5-B10)
python first/tools/fsos.py build --arch x64 --clean                 # 默认开启
python first/tools/fsos.py build --arch x64 --clean --no-sandbox    # 应同样构建成功

# 4) 启动验证 (串口哨兵)
python first/tools/fsos.py verify --timeout 30 --no-gdb
#    期望: 串口出现 FSOS_BOOT_OK; 这是权威判据, "没有 EXCEPTION" 不算成功

# 5) 单元测试 (宿主侧编译真实 .c 文件的测试)
python -m pytest first/tools/tests -v
#    或 (无 pytest 时)
python -m unittest discover -s first/tools/tests -p "test*.py" -v

# 6) ISO 路径 —— B2 的回归验证 (此前只读 1 个扇区内核)
python first/tools/fsos.py pack --iso
qemu-system-x86_64 -cdrom iso/FSOS.iso -boot d -serial file:iso_serial.log
#    期望: iso_serial.log 出现 FSOS_BOOT_OK
#    (注意: 项目记忆文件曾记录 El Torito 路径会 triple fault; 若本次仍失败,
#     需先确认 boot/iso_boot.asm 的读取循环与 KERNEL_SECT 注入值是否一致)

# 7) vmdk 路径 —— B3 的回归验证 (此前静默无产物)
python first/tools/fsos.py pack --vmdk
#    期望: 明确打印隐式启用 UEFI 打包, 并在 first/output/Auto 产出
#          FSOS_UEFI.vmdk + FSOS_UEFI.vmx

# 8) 显示分辨率偏好 —— B11/B14 的回归验证
#    在 GUI 内把分辨率改掉 -> 重启 -> 确认设置生效 (此前被静默忽略)
#    另可确认 loader.asm 读取的 LBA 与 layout.h 的 LBA_SYSCONF 一致

# 9) IDE 构建 —— B13/B14 的回归验证
cmake -S . -B build/fix-cmake -G "MinGW Makefiles"
cmake --build build/fix-cmake -j 4
#    期望: 链接成功, 不再出现 permission_check / platform_save_file 的 undefined reference

# 10) 用户态 PT 测试 (F 批次)
python first/tools/test_pt.py
#    注意: 其"逐字节对比 _upstream"一节依赖 D:\better terminal_project\pt;
#    该目录不存在时应跳过而非失败 (F/G 批次的改动点)
```

**必须人工在 VMware GUI 内实测的项目**（无法自动化）：
鼠标手感、中文文字观感、窗口/任务栏交互、`theme` 命令不再崩溃、
`python` 命令的行为、开始菜单新手提示是否出现 8 秒。

---

## 5. 本次修复的主要风险

1. **全部改动未经编译**。语法错误、缺失声明、类型不匹配都可能在构建时暴露。
   预计最可能出问题的位置：新增的 `first/kernel/core/uaccess.c/h`（B 批次，新文件）、
   `pmm.c` 的重写（A 批次，改动最大）、`bundle_pt.py` 的正则（F 批次）。
2. **`pmm` 换成真实分配器属于架构级改动**。它在启动序列中的位置（`pmm_init` 早于
   e820 总量读取）本就别扭，改动后需重点确认在 256MB 与 1024MB 两种内存下都能启动
   —— `REPAIR_NOTES.md` 记录过"用户物理页从内核堆分配"正是为了适配 256MB 虚拟机。
3. **无版本控制**。若第 4 节验证失败且无法定位，最坏情况需要手工回退。
   **强烈建议在执行验证前先 `git init` 建立基线**（见第 4 节第 0 步）。
4. **删除类改动**（`legacy_compat.c`，E 批次）以"替换为说明性注释"的方式执行，
   文件仍在磁盘上，可随时恢复其内容。

---

*本日志由修复过程同步记录。任何未在本文档中列出的文件改动都不应存在——
若发现，请以 `PROJECT_ANALYSIS.md` 的问题清单为准逐一核对。*

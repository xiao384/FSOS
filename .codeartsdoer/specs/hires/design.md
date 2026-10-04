# 高分辨率显示支持 (hires) — 技术设计文档

> 本文档将 `spec.md` 定义的需求（WHAT）转化为可落地的架构设计（HOW）。
> 设计基准：1920x1080x32 原生渲染，降级链保底 mode13h 320x200x256。

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| VBE 控制器信息获取（int 10h AX=4F00） | 完整实现：获取 VbeInfoBlock 到 0x7000，校验 'VESA' 签名 | `first/boot/loader.asm:524-534` | 100% |
| VBE 模式列表遍历框架 | 完整实现：ES:SI 读模式号列表，0xFFFF 终止，逐模式 4F01 获取信息 | `first/boot/loader.asm:539-555` | 100% |
| VBE 模式设置（int 10h AX=4F02 + LFB bit14） | 完整实现：BX=模式号\|0x4000，校验返回 AX=0x004F | `first/boot/loader.asm:569-575` | 100% |
| VBE 信息块写入 0x6400（magic 'VBE2'） | 完整实现：width/height/pitch/bpp/format/fb_addr 写入，与 vbe_info_t 一致 | `first/boot/loader.asm:576-604` | 100% |
| UEFI GOP 原生分辨率透传 | 完整实现：GOP magic 'GFXL' 校验，原生缓冲几何，逻辑 320x200 放大 | `first/kernel/drivers/gfx.c:298-322` | 100% |
| GOP g_scale 计算 min(w/320,h/200) | 完整实现：含下限钳制 s≥1、居中偏移 g_off_x/g_off_y | `first/kernel/drivers/gfx.c:302-319` | 100% |
| mode13h 320x200x256 回退路径 | 完整实现：mode13_init + DAC 调色板 + 双缓冲 | `first/kernel/drivers/gfx.c:213-222` | 100% |
| 降级链 VBE→GOP→mode13h 顺序 | 完整实现：gfx_init 依次校验 magic，失败转入下一级 | `first/kernel/drivers/gfx.c:269-328` | 100% |
| 逻辑/原生像素缩放 put_px | 完整实现：g_scale 倍数放大 + g_off 居中 + 越界裁剪 | `first/kernel/drivers/gfx.c:135-150` | 100% |
| 动态分辨率接口 gfx_width()/gfx_height() | 完整实现：返回 g_w/g_h 逻辑分辨率 | `first/kernel/drivers/gfx.c:330-331` | 100% |
| VGA_W/SCREEN_H 宏映射 | 完整实现：`#define VGA_W (gfx_width())` / `#define SCREEN_H (gfx_height())` | `first/kernel/drivers/vga.h:55-56` | 100% |
| 串口诊断日志（COM1） | 完整实现：gfx_ser_str/hex 输出 magic/几何/地址/降级原因 | `first/kernel/drivers/gfx.c:259-278,325` | 100% |
| 双缓冲机制（g_back + gfx_flip） | 完整实现：kmalloc 后台缓冲，gfx_flip 整屏拷贝前台 | `first/kernel/drivers/gfx.c:96-97,gfx_setup_backbuffer` | 100% |
| 像素格式适配 RGBX/BGRX | 完整实现：RedFieldPosition 判定，pack_rgb 移位打包 | `first/kernel/drivers/gfx.c:112-121,246-250` | 100% |
| AA 抗锯齿字形渲染 | 完整实现：gfx_draw_char_aa/gfx_draw_cjk_aa（modern_ui 特性） | `first/kernel/drivers/gfx.c:gfx_draw_char_aa` | 100% |
| 圆角/渐变/混色原语 | 完整实现：gfx_fill_round_rgb_aa/gfx_gradient_v_rgb 等（modern_ui） | `first/kernel/drivers/gfx.h:57-72` | 100% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| VBE 候选列表遍历择优（≥1920x1080 最高优先） | 遍历框架存在但硬编码匹配 640x480x32 单一模式 | 输入差异：当前 `cmp XRes,640`/`cmp YRes,480` 硬比较；需改为收集全部合格模式后排序择优。业务逻辑差异：无候选列表收集、无分辨率排序、无次优降级。 | 改造 `vbe_setup`：增加候选收集循环（0x7800 区存储候选数组）、排序、择优激活、失败尝试下一候选 |
| VBE 最低分辨率约束 ≥640x480 | gfx_init 校验仅要求 width≥320 && height≥200 | 边界差异：spec 5.1.1 规则 2 要求 VBE 路径 ≥640x480，当前 320x200 阈值会让低分辨率 VBE 模式误入 LFB 路径 | gfx_init VBE 校验条件提升为 `width>=640 && height>=480`；GOP 路径保持 ≥320x200 |
| g_font_scale 分辨率自适应 | gfx_init_lfb 硬编码 `g_font_scale=2` | 输入差异：当前固定 2x；需根据激活分辨率计算。业务差异：1920x1080 下 2x 字体仅 16px 高约占屏高 1.5%，过小不可读；需更大缩放。 | 新增 `compute_font_scale(w,h)` 函数，按屏高比例计算，gfx_init_lfb 调用 |
| 双缓冲内存容量策略（16MB 约束） | gfx_setup_backbuffer 无条件 kmalloc 全尺寸后台缓冲 | 边界差异：1920×1080×4≈8.3MB 单缓冲，双缓冲 16.6MB 可能超内核堆。当前无容量预检与降级。 | gfx_init_lfb 增加 kmalloc 失败处理：失败则尝试候选列表更低分辨率，最终回退 mode13h |
| wm.c 布局参数高分辨率缩放 | TASKBAR_H=20/TITLE_H=18/窗口初始坐标 126,16,184,140 硬编码 | 输入差异：固定 px 在 1920x1080 下过小（任务栏仅 20px 占屏高 1.85%）。业务差异：需按分辨率比例缩放或经 theme.h 登记。 | TASKBAR_H/TITLE_H 改为基于 SCREEN_H 的动态计算或 theme.h 缩放宏 |
| theme.h 视觉参数分辨率适配 | RADIUS_WINDOW=4/GRID_UNIT=2/SHADOW_OFF=2 固定 px | 输入差异：固定圆角/间距在高分辨率下视觉占比过小。业务差异：需按 g_font_scale 或分辨率档位缩放。 | theme.h 增加 `THEME_SCALE` 宏基于 gfx_font_scale()，视觉参数乘以缩放因子 |
| gfx_init VBE 路径 g_scale=1 原生渲染 | gfx_init_lfb 已设 g_scale=1, g_native=0 | 无差异，已满足 spec 5.3.1 规则 3/5 | 无需扩展（确认契约保持） |
| 降级透明性串口日志 | 已有 `[gfx] falling back to mode13h` | 差异：当前无"VBE 模式设置失败降级到次优"的日志（因无次优机制）。候选列表引入后需补充降级日志。 | vbe_setup 候选遍历失败时串口记录每候选尝试结果 |

### 1.1.3 需要新增的功能或接口

**模块一：VBE 候选列表管理（loader.asm）**

| 功能点 | 输入 | 输出 | 核心逻辑 | 依赖 |
|--------|------|------|---------|------|
| 候选模式收集 | VbeInfoBlock 模式列表指针 | 候选数组（0x7800 区） | 遍历全部模式，筛选 32bpp+LFB+DirectColor+≥640x480，写入候选条目 | BIOS int 10h |
| 候选排序 | 候选数组（未排序） | 候选数组（降序） | 按 width×height 降序，同像素总数优先 16:9 宽高比 | 无 |
| 候选择优激活 | 排序后候选数组 | 0x6400 信息块 or 失败 | 从最高分辨率开始逐个 4F02 设置，首个成功者写入 0x6400 | BIOS int 10h |
| 候选条目结构 | mode_number/width/height/bpp | 16 字节定长条目 | 内存布局：+0 mode号 +2 width +4 height +6 bpp（word 对齐） | 无 |

**模块二：字体缩放自适应（gfx.c）**

| 功能点 | 输入 | 输出 | 核心逻辑 | 依赖 |
|--------|------|------|---------|------|
| compute_font_scale | 屏幕宽 w、高 h | int 缩放因子 | 按屏高分级：h≥1080→4，h≥800→3，h≥600→2，其余→1；保证单字符高约占屏高 1/40~1/54 | 无 |

**模块三：apps 硬编码坐标替换（user/*.c）**

| 功能点 | 输入 | 输出 | 核心逻辑 | 依赖 |
|--------|------|------|---------|------|
| 坐标替换为动态计算 | VGA_W/SCREEN_H | 相对坐标 | 居中 `(VGA_W-w)/2`、比例 `VGA_W/3`、边距 `SCREEN_H-TASKBAR_H` 等 | vga.h |
| 命名常量登记 | 硬编码数值 | theme.h 宏 | FM_SIDE_W、面板宽度、控件间距等经 theme.h 登记为可缩放宏 | theme.h |

## 1.2 存量功能详细分析

### 1.2.1 loader.asm vbe_setup（VBE 探测）

- **接口契约**：入参无（实模式固定 0x7000/0x7400 缓冲区）；出参为 0x6400 信息块（magic 'VBE2' 或不写）；副作用为设置 VBE 模式（改变显示硬件状态）。
- **业务规则**：当前遍历模式列表但通过 `cmp XRes,640`/`cmp YRes,480`/`cmp BPP,32`/`cmp MemModel,6` 四重硬比较仅匹配 640x480x32 单一模式，首个匹配即设置并写入信息块，不收集候选、不排序、不择优。
- **扩展点**：`.vs_loop` 循环体（行 539-568）是候选收集的天然插入点；0x7800 以上实模式低内存空闲可用作候选数组存储区。
- **约束**：实模式 16 位段，候选数组地址需 <64KB；int 10h 调用需 ES:DI 正确设置；模式设置失败（AX≠0x004F）当前直接 `.vs_fail` 放弃，需改为尝试下一候选。

### 1.2.2 gfx.c gfx_init_lfb（LFB 激活）

- **接口契约**：入参 `const vbe_info_t* vi`（0x6400 信息块）；出参为全局状态 g_lfb/g_w/g_h/g_pitch/g_back 等；副作用为 kmalloc 分配后台缓冲。
- **业务规则**：设置 g_lfb=1、g_scale=1、g_native=0、g_buf_w=g_w（原生=逻辑），g_font_scale 硬编码 2。像素格式按 vi->format 选择移位方案。
- **扩展点**：g_font_scale 赋值行（行 254）是自适应算法的插入点；gfx_setup_backbuffer 调用（行 255）前可增加容量预检。
- **约束**：kmalloc 分配 g_buf_h×g_buf_pitch 字节，1920×1080×4≈8.3MB，需内核堆充足；g_front 直接指向物理 fb_addr，需该地址已映射（loader.asm 已映射 1GB-4GB 段）。

### 1.2.3 gfx.c gfx_init（降级链调度）

- **接口契约**：入参无；出参为激活的显示路径全局状态；副作用为初始化显示硬件 + 分配缓冲。
- **业务规则**：依次校验 0x6400 处 VBE magic（阈值 ≥320x200）→ GOP magic（阈值 ≥320x200）→ mode13h。VBE 校验通过则 gfx_init_lfb 激活并 return；GOP 校验通过则原生路径激活并 return；否则 mode13h。
- **扩展点**：VBE 校验条件（行 280-282）需提升阈值为 ≥640x480；VBE 校验通过后可增加"候选列表已在 loader 择优"的假设验证。
- **约束**：0x6400 信息块在 loader 阶段写入，内核阶段只读；三路径互斥，magic 决定路径选择。

### 1.2.4 vga.h VGA_W/SCREEN_H（动态分辨率接口）

- **接口契约**：`VGA_W` 展开为 `gfx_width()` 函数调用，返回 g_w；`SCREEN_H` 展开为 `gfx_height()`，返回 g_h。无副作用，可安全用于布局计算。
- **业务规则**：每次宏展开即函数调用，返回当前激活路径的逻辑分辨率。VBE 路径=原生分辨率，GOP 路径=320x200，mode13h=320x200。
- **扩展点**：已是最底层接口，apps 通过此宏获取分辨率即可适配所有路径。
- **约束**：宏在表达式中多次展开会多次函数调用（编译器可内联优化）；不能用于编译期常量上下文（如数组大小）。

### 1.2.5 wm.c 桌面布局

- **接口契约**：wm.c 通过 `SCREEN_W=VGA_W`、`TASKBAR_Y=SCREEN_H-TASKBAR_H` 动态计算桌面区域。窗口几何 app_t.x/y/w/h 由窗口管理器维护。
- **业务规则**：任务栏贴底（TASKBAR_Y）、窗口居中（`(VGA_W-w)/2`）、最大化铺满（保留任务栏）。但 TASKBAR_H=20、TITLE_H=18、窗口初始坐标 `{126,16,184,140}` 为硬编码。
- **扩展点**：TASKBAR_H/TITLE_H 可改为基于 SCREEN_H 的动态宏；窗口初始坐标可改为基于 SCREEN_W/SCREEN_H 的居中计算。
- **约束**：窗口几何为运行时可变状态（最大化/拖动），初始值需适配分辨率但运行时由用户操作改变。

### 1.2.6 theme.h 视觉参数

- **接口契约**：全部为编译期 `#define` 常量，供 wm/gui/app 引用。无运行时函数。
- **业务规则**：RADIUS_WINDOW=4、GRID_UNIT=2、SHADOW_OFF=2 等固定 px 值，按 320x200~640x480 基准设计。
- **扩展点**：可引入 `THEME_SCALE` 宏（基于 gfx_font_scale() 或分辨率档位），视觉参数改为 `RADIUS_WINDOW * THEME_SCALE` 形式。
- **约束**：若改为运行时缩放，则所有引用点需从编译期常量变为运行时计算，可能影响性能（原编译期折叠消失）；需评估是否值得引入运行时缩放或按分辨率档位编译期选择。

---
# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

```plantuml
@startuml
!theme plain
left to right direction

rectangle "BIOS VBE\n(int 10h)" as VBE #lightgray
rectangle "UEFI GOP\n(固件提供)" as GOP #lightgray
rectangle "QEMU/Bochs\n验证环境" as SIM #lightgray

rectangle "FSOS 图形子系统" as Sys {
  rectangle "loader.asm\nvbe_setup" as Loader
  rectangle "gfx.c\ngfx_init" as Init
  rectangle "gfx.c\ngfx_init_lfb" as LFB
  rectangle "gfx.c\ngfx_init_mode13" as M13
  rectangle "gfx.c\nput_px/flip" as Core
}

rectangle "wm.c + apps" as Apps #lightgray
rectangle "theme.h\n视觉参数" as Theme #lightgray
rectangle "vga.h\nVGA_W/SCREEN_H" as VgaH #lightgray

VBE --> Loader : 4F00/4F01/4F02
GOP --> Init : GOP信息块(0x6400)
SIM --> VBE : 模拟VBE实现
SIM --> GOP : 模拟GOP实现

Loader --> Init : VBE信息块(0x6400, magic='VBE2')
Init --> LFB : VBE校验通过
Init --> M13 : VBE+GOP均失败
LFB --> Core : 双缓冲+原生渲染
M13 --> Core : 双缓冲+8bpp

Core --> VgaH : gfx_width/height/scale
VgaH --> Apps : VGA_W/SCREEN_H宏
Theme --> Apps : 圆角/间距/字体缩放
Apps --> Core : 绘制请求(逻辑坐标)
@enduml
```

**交互说明**：
- loader.asm（实模式）经 BIOS int 10h 探测 VBE 候选并择优激活，写入 0x6400 信息块；UEFI loader 经 GOP 查询写入 0x6400（与 VBE 互斥）。
- gfx_init（保护模式内核）读取 0x6400，按 magic 分发到 LFB / GOP / mode13h 三路径。
- apps 经 vga.h 宏获取逻辑分辨率，经 theme.h 获取视觉参数，向 gfx 核心发起绘制请求。
- QEMU/Bochs 提供模拟 VBE/GOP，用于自动化验证（`python first/tools/fsos.py verify`）。

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
!theme plain

package "boot 阶段 (实模式)" as Boot {
  component "vbe_setup" as VS {
    "候选收集"
    "候选排序"
    "择优激活"
  }
  component "0x7800\n候选数组" as Cand
  component "0x6400\n信息块" as Info
  VS --> Cand : 写入候选
  VS --> Info : 择优写入
}

package "kernel 阶段 (保护模式)" as Kernel {
  component "gfx_init" as GI {
    "magic校验"
    "降级链调度"
  }
  component "gfx_init_lfb" as LFB {
    "compute_font_scale"
    "双缓冲分配"
    "像素格式适配"
  }
  component "gfx_init_mode13" as M13
  component "gfx 核心" as Core {
    "put_px (g_scale放大)"
    "gfx_flip (翻页)"
    "AA字形渲染"
  }
  component "kheap" as Heap
}

package "user 阶段" as User {
  component "vga.h\nVGA_W/SCREEN_H" as VH
  component "theme.h\n视觉参数" as TH
  component "wm.c" as WM
  component "apps" as Apps
}

Info --> GI : 读取
GI --> LFB : VBE路径
GI --> M13 : 回退
LFB --> Heap : kmalloc
LFB --> Core : 设置全局状态
M13 --> Core : 设置全局状态
Core --> VH : gfx_width/height
VH --> WM : 动态分辨率
VH --> Apps : 动态分辨率
TH --> WM : 缩放参数
TH --> Apps : 缩放参数
WM --> Core : 绘制请求
Apps --> Core : 绘制请求
@enduml
```

**模块职责**：
- **vbe_setup（loader.asm）**：实模式 VBE 候选收集、排序、择优激活。唯一改动点：将硬编码 640x480 匹配改为候选列表遍历。
- **gfx_init（gfx.c）**：降级链调度，magic 校验 + 几何校验 + 路径分发。改动点：VBE 路径阈值提升至 ≥640x480。
- **gfx_init_lfb（gfx.c）**：LFB 路径激活。改动点：g_font_scale 自适应、双缓冲容量预检。
- **gfx 核心（gfx.c）**：put_px/gfx_flip/AA 渲染。**无需改动**——g_scale 机制已完整，VBE 路径 g_scale=1 即原生渲染。
- **vga.h**：VGA_W/SCREEN_H 宏。**无需改动**——动态接口已存在。
- **theme.h**：视觉参数。改动点：引入 THEME_SCALE 缩放因子。
- **wm.c / apps**：布局与绘制。改动点：硬编码坐标替换为动态计算。

### 2.1.3 实现设计文档

#### VBE 候选择优状态机

```plantuml
@startuml
!theme plain
title VBE 候选择优状态机

[*] --> 控制器信息获取
控制器信息获取 --> 候选遍历 : 4F00成功 + 'VESA'签名
控制器信息获取 --> 放弃 : 4F00失败 / 签名不匹配

state 候选遍历 {
  [*] --> 读模式号
  读模式号 --> 模式信息获取 : mode≠0xFFFF
  读模式号 --> [*] : mode=0xFFFF(列表结束)
  模式信息获取 --> 约束校验 : 4F01成功
  模式信息获取 --> 读模式号 : 4F01失败
  约束校验 --> 写入候选 : 32bpp+LFB+DirectColor+≥640x480
  约束校验 --> 读模式号 : 不满足约束
  写入候选 --> 读模式号
}

候选遍历 --> 候选排序 : 候选数>0
候选遍历 --> 放弃 : 候选数=0

state 候选排序 : 按width×height降序\n同像素优先16:9

候选排序 --> 择优激活
state 择优激活 {
  [*] --> 设置最高候选
  设置最高候选 --> 激活成功 : 4F02返回0x004F
  设置最高候选 --> 设置下一候选 : 4F02失败
  设置下一候选 --> 设置最高候选 : 候选未耗尽
  设置下一候选 --> [*] : 候选耗尽(放弃)
  激活成功 --> [*] : 写0x6400信息块
}

放弃 --> [*] : 不写magic, gfx_init回退GOP/mode13h
@enduml
```

**状态说明**：
- **候选遍历**：遍历固件模式列表，筛选合格模式写入 0x7800 候选数组。约束条件：ModeAttributes bit0+bit7、BitsPerPixel=32、MemoryModel=6、XRes≥640、YRes≥480。
- **候选排序**：按 width×height 降序排列。同像素总数时，计算宽高比与 16:9（1.777）的偏差，偏差小者优先。
- **择优激活**：从最高分辨率候选开始逐个 int 10h AX=4F02 设置（BX=mode|0x4000 LFB 标志），首个成功者写入 0x6400 信息块并返回；失败则尝试下一候选，全部失败则不写 magic（gfx_init 自动转入 GOP/mode13h）。

#### gfx_init 降级链流程

```plantuml
@startuml
!theme plain
title gfx_init 降级链

start
:读取 0x6400 magic;
if (magic == 'VBE2'?) then (是)
  if (width≥640 && height≥480\n&& bpp==32 && pitch≥width*4\n&& fb_addr≠0?) then (是)
    :gfx_init_lfb(vi);
    :g_scale=1, 原生渲染;
    stop
  else (否)
    :串口: VBE校验失败;
  endif
endif
if (magic == 'GFXL'?) then (是)
  if (width≥320 && height≥200\n&& pitch≥width*4 && fb_addr≠0?) then (是)
    :g_scale=min(w/320,h/200);
    :逻辑320x200放大渲染;
    stop
  else (否)
    :串口: GOP校验失败;
  endif
endif
:串口: falling back to mode13h;
:gfx_init_mode13();
:320x200x256 保底;
stop
@enduml
```

#### 双缓冲内存策略决策流

```plantuml
@startuml
!theme plain
title 双缓冲内存策略

start
:计算 buf_size = height * pitch;
if (buf_size ≤ HEAP_MAX / 2?) then (是)
  :kmalloc(buf_size) 后台缓冲;
  :双缓冲模式 (推荐);
  stop
else (否)
  if (buf_size ≤ HEAP_MAX?) then (是)
    :kmalloc(buf_size) 后台缓冲;
    :单缓冲模式 (gfx_flip 直接绘制到前台,\n牺牲翻页速度换内存);
    note right
      实际上 FSOS 已是单后台缓冲 + 前台帧缓冲,
      "双缓冲"指后台+前台。此分支确认
      后台缓冲可分配即继续。
    end note
    stop
  else (否)
    :串口: LFB缓冲过大, 降级;
    :尝试候选列表更低分辨率;
    if (更低候选可用?) then (是)
      :激活更低分辨率;
      stop
    else (否)
      :回退 mode13h;
      stop
    endif
  endif
endif
@enduml
```

**内存策略说明**：
- FSOS 的"双缓冲"实际为：后台缓冲（g_back，内核堆 kmalloc）+ 前台帧缓冲（g_front，硬件 LFB 物理地址）。gfx_flip 将 g_back 整屏拷贝到 g_front。
- 1920×1080×4 = 8,294,400 字节 ≈ 7.9MB。仅需确认内核堆可分配此尺寸的后台缓冲。前台帧缓冲由硬件提供，不占内核堆。
- 若 kmalloc 失败（内核堆不足），降级到候选列表中更低分辨率模式（更小缓冲），最终回退 mode13h（320×200×1 = 64KB，必定可分配）。

#### g_font_scale 自适应算法

```
compute_font_scale(width, height):
  // 目标：单字符高度约占屏高 1/40~1/54，保证可读性
  // 基准字体 8x8，缩放后字符高 = 8 * font_scale
  // 约束：8 * font_scale ≈ height / 40  =>  font_scale ≈ height / 320
  if height >= 1080:  return 4   // 8*4=32px, 1080/32≈33行
  if height >= 800:   return 3   // 8*3=24px, 800/24≈33行
  if height >= 600:   return 2   // 8*2=16px, 600/16≈37行
  if height >= 480:   return 2   // 8*2=16px, 480/16=30行
  return 1                      // 320x200 等，8px 原始
```

**算法说明**：按屏高分档选择字体缩放因子，保证单字符高度约占屏高 1/30~1/37，可读且不过大。VBE LFB 路径调用此函数替代硬编码 `g_font_scale=2`。GOP 路径保持 `g_font_scale=g_scale`（逻辑 320x200 放大，字体随缩放）不变。mode13h 路径保持 `g_font_scale=1` 不变。

## 2.2 接口设计

### 2.2.1 总体设计

| 接口分类 | 接口名 | 所在文件 | 稳定性 | 变更类型 |
|---------|--------|---------|--------|---------|
| VBE 候选管理 | vbe_setup | loader.asm | 稳定 | 改造（内部逻辑） |
| 显示初始化 | gfx_init | gfx.c | 稳定 | 改造（校验阈值） |
| LFB 激活 | gfx_init_lfb | gfx.c | 稳定 | 改造（font_scale 自适应） |
| 分辨率查询 | gfx_width/gfx_height/gfx_scale/gfx_font_scale | gfx.c | 稳定 | 无变更 |
| 字体缩放计算 | compute_font_scale | gfx.c | 新增 | 新增（内部静态函数） |
| 视觉参数 | THEME_SCALE / 动态 TASKBAR_H 等 | theme.h / wm.c | 实验 | 新增宏 |
| 布局接口 | VGA_W / SCREEN_H | vga.h | 稳定 | 无变更 |

**接口变更策略**：所有对外接口（gfx.h 公开函数、vga.h 宏）签名不变，仅内部实现改造。apps 通过既有 VGA_W/SCREEN_H 接口自动获得高分辨率适配能力，无需学习新接口。

### 2.2.2 接口清单

#### 接口组一：VBE 候选管理（loader.asm 内部，无 C 接口）

**vbe_setup（改造后）**

- **签名**：`vbe_setup:` （汇编标签，无参数，通过 0x6400/0x7000/0x7400/0x7800 内存区传递数据）
- **业务说明**：实模式 VBE 候选收集、排序、择优激活。成功写入 0x6400 信息块（magic 'VBE2'），失败不写 magic。
- **前置条件**：实模式、BIOS int 10h 可用、0x7000/0x7400/0x7800 内存区可写。
- **后置条件**：成功时 0x6400 处为有效 vbe_info_t（magic='VBE2'，几何合法）；失败时 0x6400 magic 不为 'VBE2'。
- **异常映射**：4F00 失败→跳过 VBE；4F01 失败→跳过该模式；4F02 失败→尝试下一候选；候选耗尽→不写 magic。
- **内存布局**：
  - 0x7000：VBE Controller Info（512B，4F00 写入）
  - 0x7400：Mode Info Block（256B，4F01 写入）
  - 0x7800：候选数组（每条目 8 字节：+0 mode号 word, +2 width word, +4 height word, +6 bpp byte + padding），最多 32 条目 = 256B，0x7800-0x7900
  - 0x6400：输出信息块（vbe_info_t，28 字节）

#### 接口组二：字体缩放计算（gfx.c 新增内部函数）

**compute_font_scale**

- **签名**：`static int compute_font_scale(int width, int height)`
- **业务说明**：根据激活分辨率计算字体缩放因子，保证文本可读性。
- **前置条件**：width>0 && height>0。
- **后置条件**：返回值 ≥1。
- **异常映射**：无异常（纯计算函数）。
- **调用示例**：
  ```c
  // gfx_init_lfb 内部，替代原 g_font_scale = 2;
  g_font_scale = compute_font_scale(g_w, g_h);
  ```

#### 接口组三：显示初始化（gfx.c 改造，签名不变）

**gfx_init（改造后）**

- **签名**：`void gfx_init(void)` （不变）
- **业务说明**：降级链调度。改造点：VBE 路径校验阈值从 width≥320&&height≥200 提升为 width≥640&&height≥480。
- **前置条件**：0x6400 信息块已由 loader 阶段写入（或未写）。
- **后置条件**：激活三路径之一，g_w/g_h/g_back 等全局状态就绪。
- **异常映射**：VBE 校验失败→GOP 路径；GOP 校验失败→mode13h；mode13h 必定成功。
- **调用示例**：
  ```c
  // kernel 主初始化序列中调用（已有，不变）
  gfx_init();
  // 之后 apps 通过 VGA_W/SCREEN_H 获取逻辑分辨率
  ```

**gfx_init_lfb（改造后）**

- **签名**：`static void gfx_init_lfb(const vbe_info_t* vi)` （不变）
- **业务说明**：LFB 路径激活。改造点：g_font_scale 从硬编码 2 改为 compute_font_scale(vi->width, vi->height)；增加 kmalloc 失败处理。
- **前置条件**：vi 已通过 magic + 几何校验。
- **后置条件**：g_lfb=1, g_scale=1, g_font_scale=compute_font_scale(w,h), g_back 分配成功。
- **异常映射**：kmalloc 失败→gfx_init 回退（需改为可传播失败的返回值，或通过 g_back=NULL 检测）。

#### 接口组四：视觉参数缩放（theme.h 新增宏）

**THEME_SCALE**

- **签名**：`#define THEME_SCALE (gfx_font_scale())` （运行时缩放因子）
- **业务说明**：视觉参数缩放基准，基于当前字体缩放因子。VBE 1920x1080 下为 4，640x480 下为 2，320x200 下为 1。
- **前置条件**：gfx_init 已调用。
- **后置条件**：返回正整数。
- **使用示例**：
  ```c
  // theme.h 中视觉参数改为缩放形式
  #define TASKBAR_H  (20 > 0 ? 20 : 20)  // 原固定值
  // 改为
  #define TASKBAR_H_BASE 20
  #define TASKBAR_H  (TASKBAR_H_BASE * THEME_SCALE / 2)  // 按 font_scale 缩放
  ```
  **注意**：此方案将编译期常量变为运行时表达式，需评估所有引用点影响。替代方案：按分辨率档位编译期选择（`#if HIRES_TIER >= 2`），避免运行时开销。具体方案在任务规划阶段确定。

## 2.3 数据模型

### 2.3.1 设计目标

- **支持的业务场景**：VBE LFB 高分辨率原生渲染（1920x1080+）、UEFI GOP 原生放大、mode13h 保底回退。
- **性能目标**：gfx_flip 1920x1080x32 耗时 ≤50ms（8MB memcpy）；VBE 探测 ≤500ms。
- **容量目标**：后台缓冲 ≤8.3MB（1920×1080×4），内核堆可承载。
- **兼容策略**：GOP 路径逻辑分辨率 320x200 不变、mode13h 路径不变、apps 动态适配接口不变。

### 2.3.2 模型实现

#### 核心数据结构类图

```plantuml
@startuml
!theme plain
title hires 数据结构

class vbe_info_t {
  + magic : uint32_t
  + width : uint32_t
  + height : uint32_t
  + pitch : uint32_t
  + bpp : uint32_t
  + format : uint32_t
  + fb_addr : uint64_t
}

class gop_info_t {
  + magic : uint32_t
  + width : uint32_t
  + height : uint32_t
  + pitch : uint32_t
  + bpp : uint32_t
  + format : uint32_t
  + fb_addr : uint64_t
}

class vbe_candidate_t <<新增, 汇编内存区>> {
  + mode_number : uint16_t
  + width : uint16_t
  + height : uint16_t
  + bpp : uint8_t
}

class gfx_runtime_state {
  - g_lfb : int
  - g_w : int
  - g_h : int
  - g_pitch : int
  - g_bpp : int
  - g_back : uint8_t*
  - g_front : void*
  - g_font_scale : int
  - g_buf_w : int
  - g_buf_h : int
  - g_scale : int
  - g_off_x : int
  - g_off_y : int
  - g_native : int
}

note right of vbe_candidate_t
  存储于实模式 0x7800 区
  每条目 8 字节, 最多 32 条目
  候选收集后按 width×height 降序排序
end note

note right of gfx_runtime_state
  已存在 (gfx.c 静态全局)
  改造点: g_font_scale
  从硬编码 2 改为
  compute_font_scale(w,h)
end note

vbe_info_t ..> gfx_runtime_state : gfx_init_lfb 激活
gop_info_t ..> gfx_runtime_state : gfx_init GOP 路径激活
vbe_candidate_t --> vbe_info_t : 择优激活后写入
@enduml
```

#### 对象生命周期与状态流转

| 对象 | 创建 | 激活 | 销毁 |
|------|------|------|------|
| vbe_candidate_t[] | loader.asm vbe_setup 候选遍历阶段（0x7800 区） | 排序后择优 4F02 设置 | 进入保护模式后废弃（实模式数据） |
| vbe_info_t | loader.asm 择优激活成功后写入 0x6400 | gfx_init 读取并校验 | 内核阶段只读，不销毁 |
| gop_info_t | UEFI loader 查询 GOP 后写入 0x6400 | gfx_init 读取并校验 | 内核阶段只读，不销毁 |
| gfx_runtime_state | gfx_init 调用时初始化 | gfx_init_lfb / GOP / mode13 设置 | 系统关机时随内核消亡 |

#### 持久化策略

- **vbe_info_t / gop_info_t**：存储于物理 0x6400 低内存区，loader 阶段写入、kernel 阶段只读。不持久化到磁盘——每次启动重新探测。
- **vbe_candidate_t[]**：临时存储于实模式 0x7800 区，仅 vbe_setup 执行期间存在，进入保护模式后废弃。
- **gfx_runtime_state**：内核静态全局变量，生命周期等于内核运行期，不持久化。
- **g_back（后台缓冲）**：kmalloc 分配的内核堆内存，生命周期等于 gfx 子系统激活期，不持久化。

---

## 2.4 关键算法

### 2.4.1 VBE 候选收集与排序算法（loader.asm）

**输入**：VbeInfoBlock 模式列表指针（ES:SI）
**输出**：0x7800 区候选数组（降序排列）

```
算法 vbe_collect_and_sort:
  1. candidate_count = 0
  2. FOR each mode_number IN 模式列表 (0xFFFF 终止):
     a. 4F01 获取 ModeInfoBlock 到 0x7400
     b. IF 4F01 失败: CONTINUE
     c. 校验 ModeAttributes bit0(支持) + bit7(LFB) 均置位
     d. 校验 BitsPerPixel(+25) == 32
     e. 校验 MemoryModel(+27) == 6 (DirectColor)
     f. 校验 XRes(+18) >= 640 && YRes(+20) >= 480
     g. IF 全部校验通过:
        - 写入 0x7800 + candidate_count * 8: {mode_number, XRes, YRes, 32}
        - candidate_count++
        - IF candidate_count >= 32: BREAK  (候选上限)
  3. // 简单选择排序: 按 width*height 降序
     FOR i = 0 TO candidate_count-2:
       max_idx = i
       FOR j = i+1 TO candidate_count-1:
         IF area(j) > area(max_idx): max_idx = j
         ELSE IF area(j) == area(max_idx):
           // 同像素优先 16:9 宽高比
           IF aspect_16_9_diff(j) < aspect_16_9_diff(max_idx): max_idx = j
       SWAP candidate[i], candidate[max_idx]
  4. RETURN candidate_count
```

**复杂度**：候选收集 O(N)（N=模式列表长度，通常 <50）；排序 O(M²)（M=候选数，M≤32），M²≤1024 次比较，实模式下可接受。

### 2.4.2 择优激活算法（loader.asm）

**输入**：降序候选数组、candidate_count
**输出**：0x6400 信息块 or 不写 magic

```
算法 vbe_activate_best:
  FOR i = 0 TO candidate_count-1:
    a. BX = candidate[i].mode_number | 0x4000  (LFB 标志)
    b. AX = 0x4F02, int 0x10
    c. IF AX == 0x004F:  // 设置成功
       - 从 0x7400 读取该候选的 ModeInfoBlock (需重新 4F01 或缓存)
       - 写 0x6400 信息块: magic='VBE2', width, height, pitch, bpp, format, fb_addr
       - RETURN 成功
    d. // 设置失败, 尝试下一候选
  RETURN 失败  // 全部候选耗尽, 不写 magic
```

**关键决策**：择优激活需在 4F02 设置成功后再次读取模式信息（或缓存排序时保留的 ModeInfoBlock）。为简化实现，候选收集阶段可将每个合格模式的完整 ModeInfoBlock 缓存到 0x7800+256 之后的区域（每块 256B，32 块 = 8KB，0x7900-0x9900，实模式 <64KB 可用）。

### 2.4.3 g_font_scale 自适应算法（gfx.c）

已在 2.1.3 节详述。按屏高分档返回缩放因子，保证单字符高约占屏高 1/30~1/37。

### 2.4.4 双缓冲容量预检算法（gfx.c）

```
算法 check_backbuffer_capacity(buf_size):
  1. g_back = kmalloc(buf_size)
  2. IF g_back != NULL: RETURN 成功
  3. // 分配失败, 串口记录
  4. gfx_ser_str("[gfx] LFB backbuffer alloc failed, size=")
  5. gfx_ser_hex(buf_size)
  6. RETURN 失败
```

**失败处理**：gfx_init_lfb 检测 g_back==NULL 时，不激活 LFB 路径，gfx_init 继续尝试 GOP/mode13h。由于 loader 阶段已择优激活最高分辨率，此处失败意味着该分辨率缓冲过大，需降级。可选增强：gfx_init_lfb 接受候选列表，分配失败时尝试更低候选（需 loader 将候选列表也写入内核可读区域）。首期实现可选简化：分配失败直接回退 mode13h（spec 5.1.3 异常场景 4 允许）。

---

## 2.5 与现有代码的集成点

### 2.5.1 loader.asm 集成

| 集成点 | 位置 | 改动内容 | 影响范围 |
|--------|------|---------|---------|
| vbe_setup 候选收集 | `loader.asm:539-568`（.vs_loop 循环体） | 将 `cmp XRes,640`/`cmp YRes,480` 硬比较改为 `XRes≥640 && YRes≥480` 范围校验，合格模式写入 0x7800 候选数组 | 仅 vbe_setup 内部 |
| vbe_setup 排序 | `loader.asm:568` 之后（.vs_loop 结束后） | 新增候选排序循环（选择排序，按 width×height 降序） | 仅 vbe_setup 内部 |
| vbe_setup 择优激活 | `loader.asm:569-604`（原单模式设置+信息块写入） | 改为遍历候选数组逐个 4F02 设置，首个成功者写入 0x6400 | 仅 vbe_setup 内部 |
| 候选数组存储区 | 0x7800-0x7900（256B） | 新增内存区使用，需确认无冲突 | 实模式低内存 |

**内存区冲突检查**：0x7000（VBE Controller Info 512B）、0x7400（Mode Info 256B）已使用。0x7800-0x7900（候选数组 256B）与 0x7900-0x9900（缓存 ModeInfoBlock 8KB）需确认未被 loader 其他部分使用。实模式 0x7800-0x9900 在常规 loader 中空闲（boot sector 0x7C00 以下、kernel load 区 0x10000 以上不冲突）。

### 2.5.2 gfx.c 集成

| 集成点 | 位置 | 改动内容 | 影响范围 |
|--------|------|---------|---------|
| gfx_init VBE 校验阈值 | `gfx.c:280-282` | `width>=320 && height>=200` 改为 `width>=640 && height>=480` | 仅 VBE 路径校验 |
| gfx_init_lfb font_scale | `gfx.c:254` | `g_font_scale = 2` 改为 `g_font_scale = compute_font_scale(g_w, g_h)` | LFB 路径字体缩放 |
| compute_font_scale 新增 | `gfx.c` gfx_init_lfb 之前 | 新增静态函数 | 内部新增 |
| gfx_init_lfb 缓冲预检 | `gfx.c:255`（gfx_setup_backbuffer 调用后） | 检测 g_back==NULL，失败则不激活 LFB | LFB 路径容错 |

### 2.5.3 theme.h / wm.c 集成

| 集成点 | 位置 | 改动内容 | 影响范围 |
|--------|------|---------|---------|
| THEME_SCALE 宏 | `theme.h` 新增 | `#define THEME_SCALE (gfx_font_scale())` 或编译期档位选择 | 所有引用 theme.h 视觉参数处 |
| TASKBAR_H 动态化 | `wm.c:39` | `#define TASKBAR_H 20` 改为基于 SCREEN_H 或 THEME_SCALE 的动态值 | wm.c 任务栏布局 |
| TITLE_H 动态化 | `wm.c:41` | `#define TITLE_H 18` 改为动态值 | wm.c 窗口标题栏 |
| 窗口初始坐标 | `wm.c:106`（app_t 数组初始化） | `{126,16,184,140}` 改为基于 SCREEN_W/SCREEN_H 的居中计算 | wm.c 窗口初始位置 |

### 2.5.4 apps 硬编码坐标替换清单

| 文件 | 行号 | 硬编码 | 替换为 | 说明 |
|------|------|--------|--------|------|
| app.c | 54-55 | `180,18,310,150` | `(VGA_W-pw)/2, ty, (VGA_W+pw)/2, ty+ph` | 用户面板居中 |
| app.c | 148 | `40` | `(SCREEN_H-th)/2` 基础 | 欢迎信息垂直居中 |
| app.c | 169-170 | `VGA_W/3`, `SCREEN_H/2-20` | 已动态（确认保留） | 图标区动态布局 |
| app.c | 233 | `150` | `col_x`（基于 VGA_W 的列坐标） | 角色列 |
| app.c | 238-239 | `200,18,310,150` | `(VGA_W-pw)/2, ty, ...` | 另一面板居中 |
| installer.c | 294-301 | `40,50,150` / `150,165,70` | 基于 VGA_W/SCREEN_H 的相对坐标 | 安装向导控件 |
| filemgr.c | 23 | `FM_SIDE_W=72` | `FM_SIDE_W = VGA_W / 4`（或经 theme.h 缩放） | 侧边栏宽度 |
| filemgr.c | 412 | `200` | `SCREEN_H` 相关计算 | 高度假设 |
| terminal.c | 154-155 | `13` | `TITLE_H - 5` 或动态 | 标题栏高度 |
| devstudio.c | 184-185 | `480` | `SCREEN_H * 2` 或足够大常量 | 缓冲区上限（非坐标） |
| editor.c | 159 | `480` | 同上 | 缓冲区上限 |
| wm.c | 973-974 | `300` | `VGA_W - 10` 或动态 | 标题栏宽度 |

**替换策略**：
1. **居中类**：`x = (VGA_W - w) / 2`、`y = (SCREEN_H - h) / 2`，适配所有分辨率。
2. **比例类**：`col_w = VGA_W / 3`、`side_w = VGA_W / 4`，按屏幕宽度比例分配。
3. **边距类**：`y = SCREEN_H - TASKBAR_H - margin`，贴底/贴边布局。
4. **命名常量类**：`FM_SIDE_W`、面板宽度等经 theme.h 登记为可缩放宏，避免散落硬编码。
5. **缓冲区上限类**：`480` 等非坐标常量改为基于 SCREEN_H 的动态值或足够大的命名常量。

---

## 2.6 风险与缓解策略

### 2.6.1 技术风险

| 风险 | 影响 | 概率 | 缓解策略 |
|------|------|------|---------|
| 内核堆不足分配 8.3MB 后台缓冲 | LFB 路径激活失败，降级 mode13h | 中 | gfx_init_lfb 检测 kmalloc 返回值，失败回退；可配置内核堆增大；首期可接受降级 |
| VBE 候选 ModeInfoBlock 缓存区 0x7900-0x9900 与 loader 其他数据冲突 | 候选收集数据损坏，择优失败 | 低 | 确认 loader 内存布局，0x7900-0x9900 空闲；候选上限 32 足够 |
| 候选排序算法在实模式下性能不足 | 启动延迟增加 | 低 | 选择排序 O(M²)，M≤32，≤1024 次比较，实模式下 <1ms |
| g_font_scale 自适应在高分辨率下字体过大 | UI 元素被过大字体撑开 | 低 | 算法按屏高分档，最大 4x（32px 字符），约占屏高 1/33，可接受 |
| theme.h 视觉参数运行时缩放引入性能开销 | 布局计算变慢 | 低 | 评估编译期档位选择替代运行时缩放；或确认 gfx_font_scale() 已内联 |
| apps 硬编码坐标替换遗漏 | 高分辨率下个别控件位置异常 | 中 | 逐文件审查 + 1920x1080 下逐 app 手动验证 + QEMU 自动化验证 |
| VBE 模式设置成功但帧缓冲物理地址未映射 | 写入 LFB 触发 #PF triple fault | 低 | loader.asm 已映射 1GB-4GB 段覆盖 LFB；gfx_init 校验 fb_addr 非零 |
| QEMU/Bochs 模拟 VBE 不提供 1920x1080 模式 | 验证环境无法测试目标分辨率 | 中 | 使用 `-vga virtio` 或 Bochs `vbe` 选项配置高分辨率；或 UEFI GOP 路径验证 |

### 2.6.2 兼容性风险

| 风险 | 影响 | 缓解策略 |
|------|------|---------|
| GOP 路径逻辑分辨率 320x200 契约被破坏 | UEFI 启动下 apps 布局错乱 | gfx_init GOP 路径代码不改动，g_w=320/g_h=200 保持 |
| mode13h 回退路径行为改变 | 低分辨率启动异常 | gfx_init_mode13 代码不改动 |
| apps 动态布局在 320x200 下行为改变 | 低分辨率下外观与当前版本不一致 | 替换坐标时保持 320x200 下的计算结果与原硬编码值一致（如 `(VGA_W-w)/2` 在 320 下等于原居中值） |

### 2.6.3 验证策略

| 验证项 | 方法 | 通过标准 |
|--------|------|---------|
| VBE 1920x1080 激活 | QEMU `-vga std -m 256` + VBE 模式列表含 1920x1080 | 串口日志 `[gfx] activating LFB path`，gfx_width()=1920 |
| VBE 次优降级 | QEMU 配置仅含 1280x720 模式 | 激活 1280x720，不黑屏 |
| VBE 全部失败回退 | QEMU `-vga cirrus`（无 32bpp LFB） | 回退 mode13h，串口日志记录 |
| GOP 路径不变 | UEFI 启动 + GOP 1920x1080 | gfx_width()=320, g_scale=5，apps 布局与当前一致 |
| 双缓冲分配 | 1920x1080 激活后桌面渲染 | 无 kmalloc 失败日志，gfx_flip 正常 |
| apps 适配 | 1920x1080 下逐 app 打开 | 控件居中、不溢出、无空白边缘 |
| 低分辨率兼容 | 320x200 mode13h 启动 | 外观与当前版本一致 |
| 构建验证 | `python first/tools/fsos.py build` | 编译无错误/警告 |
| 运行验证 | `python first/tools/fsos.py verify --timeout 25 --no-gdb` | 验证通过 |

---

## 2.7 实现优先级与分阶段建议

| 阶段 | 内容 | 依赖 | 验证 |
|------|------|------|------|
| P1 核心 | loader.asm VBE 候选择优改造 | 无 | QEMU 串口日志确认 1920x1080 激活 |
| P1 核心 | gfx.c gfx_init 校验阈值提升 + font_scale 自适应 | P1 loader 改造 | 串口日志确认 font_scale=4 |
| P1 核心 | gfx.c 双缓冲容量预检 | P1 gfx_init_lfb | kmalloc 失败场景测试 |
| P2 适配 | wm.c TASKBAR_H/TITLE_H 动态化 | P1 核心 | 1920x1080 桌面渲染 |
| P2 适配 | theme.h THEME_SCALE 引入 | P1 核心 | 视觉参数缩放验证 |
| P2 适配 | apps 硬编码坐标替换（app.c/installer.c/filemgr.c/terminal.c/devstudio.c/editor.c） | P2 wm/theme | 逐 app 1920x1080 验证 |
| P3 验证 | QEMU/Bochs 高分辨率验证 + 降级链测试 | P1+P2 | `fsos.py verify` 通过 |
| P3 验证 | 低分辨率兼容性回归 | P1+P2 | 320x200/640x480 外观一致 |

**说明**：P1 为显示核心改造，使 1920x1080 可激活并原生渲染；P2 为 UI 适配，使 apps 在高分辨率下布局正确；P3 为验证与回归。具体任务分解由 spec-task-agent 在 tasks.md 中规划。

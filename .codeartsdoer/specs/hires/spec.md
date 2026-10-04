# 高分辨率显示支持 (hires)

# **1. 组件定位**

## **1.1 核心职责**
本组件负责将 FSOS 图形子系统的显示分辨率从当前最高 640x480x32 提升至 1920x1080x32 或更高，实现高清晰度原生渲染与精致非像素风 UI 呈现。

## **1.2 核心输入**
1. **VBE 模式列表**：BIOS int 10h 返回的 VBE 控制器与模式信息块，来源 loader.asm 实模式探测，包含可用分辨率、位深、帧缓冲物理地址。
2. **UEFI GOP 信息块**：UEFI loader 写入物理 0x6400 的 GOP 帧缓冲描述（magic 'GFXL'），包含原生分辨率、pitch、像素格式、帧缓冲地址。
3. **用户期望分辨率**：1920x1080 或更高（本规格的目标基准）。
4. **apps 绘制请求**：窗口管理器与各应用经 gfx/vga 接口发起的绘制调用，携带逻辑坐标。

## **1.3 核心输出**
1. **激活的高分辨率帧缓冲**：按探测到的最高可用分辨率初始化线性帧缓冲，供 gfx 核心双缓冲渲染。
2. **逻辑分辨率与缩放参数**：gfx_width()/gfx_height() 返回的逻辑分辨率、gfx_scale() 返回的逻辑→原生缩放倍数，供 apps 布局计算。
3. **呈现画面**：1920x1080 或更高分辨率下的桌面、窗口、控件、文本、图标渲染结果。
4. **回退模式**：当目标分辨率不可用时，降级到次优分辨率或 mode13h 320x200 的状态信号。

## **1.4 职责边界**
1. **不负责** UEFI 固件本身的配置或 GOP 模式选择——GOP 原生分辨率由固件决定，本组件仅消费固件提供的信息。
2. **不负责** 显卡硬件驱动的寄存器级编程——VBE 模式设置通过 BIOS int 10h 调用完成，不直接操作 GPU 寄存器。
3. **不负责** 字体资源的重新设计——字体位图沿用现有 8x8/16x16 内核内置字体，仅调整缩放与抗锯齿策略。
4. **不负责** 窗口管理器布局算法的重写——WM 布局逻辑保持不变，仅适配新的分辨率参数。
5. **不负责** 多显示器、多屏拼接、DPI 按显示器动态切换等扩展能力——本期聚焦单屏高分辨率。

# **2. 领域术语**

**原生分辨率**
: 物理显示设备或模拟器实际输出的像素行列数，如 1920x1080，是画面最终呈现的几何。

**逻辑分辨率**
: apps 与窗口管理器在代码中使用的坐标空间尺寸，由 gfx_width()/gfx_height() 返回，可能与原生分辨率不同。

**缩放倍数 (g_scale)**
: 逻辑像素映射到原生像素的整数放大因子，当逻辑分辨率 < 原生分辨率时 >1，用于将低分辨率逻辑画面放大渲染到高分辨率原生帧缓冲。

**VBE LFB 路径**
: 经 BIOS VBE 调用设置线性帧缓冲模式后，gfx 核心直接以 32bpp 真彩写入帧缓冲的显示路径，逻辑分辨率等于原生分辨率。

**UEFI GOP 原生路径**
: UEFI 启动时由 loader 提供 GOP 帧缓冲信息，gfx 核心以逻辑分辨率绘制并按 g_scale 放大到原生分辨率的显示路径。

**mode13h 回退路径**
: 当 VBE 与 GOP 均不可用时，使用 VGA mode 13h 320x200x256 8bpp 调色板模式的保底显示路径。

**分辨率候选列表**
: VBE 模式列表中满足位深 32bpp、支持线性帧缓冲、MemoryModel=DirectColor 约束的全部模式，按分辨率从高到低排序，供择优激活。

**非像素风呈现**
: UI 不呈现可见像素颗粒感，通过原生高分辨率渲染、抗锯齿字形、圆角与渐变原语实现精致视觉效果。

# **3. 角色与边界**

## **3.1 核心角色**
- **系统用户**：启动 FSOS 并观察桌面、窗口、应用的最终使用者，期望在高分辨率屏幕上获得清晰精致的视觉体验。

## **3.2 外部系统**
- **BIOS VBE 接口**：提供 int 10h AX=4F00/4F01/4F02 调用，返回 VBE 控制器信息、模式信息、设置线性帧缓冲模式。
- **UEFI GOP 接口**：由 UEFI loader 查询 Graphics Output Protocol，将帧缓冲信息写入物理 0x6400 供内核消费。
- **gfx 图形核心**：消费分辨率信息块，初始化双缓冲，提供绘制原语接口。
- **窗口管理器 (wm.c) 与 apps**：经 vga.h/gfx.h 接口获取分辨率参数并执行布局与绘制。
- **QEMU/Bochs 验证环境**：提供模拟 VBE/GOP 实现，用于分辨率提升后的自动化验证。

## **3.3 交互上下文**
```plantuml
@startuml
!theme plain
left to right direction

actor "系统用户" as User
rectangle "FSOS 图形子系统" as Gfx {
  rectangle "分辨率探测与择优" as Probe
  rectangle "gfx 图形核心" as Core
}

User --> Probe : 启动系统
rectangle "BIOS VBE" as VBE #lightgray
rectangle "UEFI GOP" as GOP #lightgray
VBE --> Probe : 模式列表/帧缓冲信息
GOP --> Probe : GOP 信息块 (0x6400)
Probe --> Core : 激活分辨率+帧缓冲参数
Core --> User : 高分辨率画面呈现

rectangle "WM + apps" as Apps #lightgray
Apps --> Core : 绘制请求 (逻辑坐标)
Core --> Apps : gfx_width/height/scale
@enduml
```

# **4. DFX约束**

## **4.1 性能**
1. 1920x1080x32 帧缓冲双缓冲内存占用不超过 16MB（1920×1080×4×2 ≈ 16.6MB，需确认内核堆容量或改用单缓冲策略）。
2. gfx_flip() 整屏翻页在 1920x1080x32 下耗时不超过 50ms（约 8MB memcpy），保证桌面交互无明显卡顿。
3. 抗锯齿字形渲染单字符在 g_scale≤6 时耗时不超过 100μs，保证文本滚动流畅。
4. VBE 模式探测遍历候选列表总耗时不超过 500ms，避免启动阶段过长等待。

## **4.2 可靠性**
1. 目标分辨率 1920x1080 不可用时，必须自动降级到候选列表中次优可用分辨率，禁止黑屏或崩溃。
2. 候选列表全部不可用时，必须回退到 mode13h 320x200x256，保证系统始终可显示。
3. 分辨率信息块必须校验 magic、几何合法性（width≥320、height≥200、pitch≥width×bpp/8）、帧缓冲地址非零后方可激活，禁止使用未校验数据。
4. 帧缓冲内存映射失败时必须回退到安全模式，禁止向无效地址写入。

## **4.3 安全性**
1. VBE 帧缓冲物理地址必须落在已映射的 supervisor 内存区域（当前 1GB-4GB 段），禁止越界写入未映射地址引发缺页故障。
2. 分辨率信息块读取前必须验证 magic 字段，禁止消费未初始化的垃圾数据。

## **4.4 可维护性**
1. gfx_init() 必须经串口（COM1）输出激活路径、分辨率、pitch、帧缓冲地址等诊断信息，便于启动阶段问题定位。
2. 分辨率候选列表与择优策略必须可经编译期配置调整（如目标分辨率、最低可接受分辨率），禁止散落硬编码。

## **4.5 兼容性**
1. 现有 UEFI GOP 原生路径行为必须保持不变——逻辑分辨率 320x200、g_scale 放大、apps 零改动的既有契约不得破坏。
2. 现有 mode13h 回退路径行为必须保持不变——320x200x256 8bpp 调色板模式的保底能力不得削弱。
3. apps 中使用 VGA_W/SCREEN_H 动态适配的代码在分辨率提升后必须正常工作，禁止因坐标越界崩溃。
4. apps 中存在硬编码坐标（如 320、200、480、310、150 等）的代码必须完成适配，禁止在高分辨率下布局错乱或控件溢出。

# **5. 核心能力**

## **5.1 VBE LFB 高分辨率探测与激活**

### **5.1.1 业务规则**
1. **分辨率候选择优规则**：VBE 探测必须遍历固件提供的全部模式，筛选满足 32bpp、LFB 支持、DirectColor 内存模型的模式，按分辨率从高到低排序，优先激活不低于 1920x1080 的最高可用模式。
   a. 验收条件：[固件提供 1920x1080x32 LFB 模式] → [激活 1920x1080x32，gfx_width()=1920，gfx_height()=1080]
   b. 验收条件：[固件提供 2560x1440x32 与 1920x1080x32] → [激活 2560x1440x32（更高优先）]
   c. 验收条件：[固件仅提供 1280x720x32] → [激活 1280x720x32（次优降级，不黑屏）]

2. **最低分辨率约束**：激活的 VBE LFB 模式分辨率不得低于 640x480，低于此值的模式不得进入候选列表。
   a. 验收条件：[固件仅提供 320x200x32 LFB 模式] → [跳过该模式，回退 mode13h]

3. **模式设置规则**：激活 VBE 模式必须使用 int 10h AX=4F02 且 BX 设置 bit14（LFB 标志），设置失败必须跳到下一候选。
   a. 验收条件：[int 10h 返回 AX≠0x004F] → [尝试候选列表下一模式]

4. **信息块写入规则**：成功激活后必须将 width、height、pitch、bpp、format、fb_addr 写入物理 0x6400 并设置 magic 'VBE2'，格式与现有 vbe_info_t 结构一致。
   a. 验收条件：[激活 1920x1080x32] → [0x6400 处 magic='VBE2'，width=1920，height=1080，bpp=32]

5. **禁止项**：禁止硬编码单一目标分辨率（如仅探测 1920x1080），必须支持候选列表择优以适配不同硬件。
   a. 验收条件：[固件不支持 1920x1080 但支持 1600x900] → [激活 1600x900，而非失败回退]

### **5.1.2 交互流程**
```plantuml
@startuml
!theme plain
participant "loader.asm\nvbe_setup" as Loader
participant "BIOS VBE\n(int 10h)" as VBE
participant "gfx.c\ngfx_init" as Gfx
participant "gfx.c\ngfx_init_lfb" as LFB

Loader -> VBE : AX=4F00 获取控制器信息
VBE --> Loader : VbeInfoBlock (模式列表指针)
loop 遍历候选模式 (高→低)
  Loader -> VBE : AX=4F01 获取模式信息
  VBE --> Loader : ModeInfoBlock
  alt 满足 32bpp + LFB + DirectColor + ≥640x480
    Loader -> VBE : AX=4F02 设置模式 (LFB)
    VBE --> Loader : 成功/失败
    alt 设置成功
      Loader -> Loader : 写 0x6400 信息块 (magic='VBE2')
    end
  end
end
Loader -> Gfx : 进入保护模式, 调用 gfx_init()
Gfx -> Gfx : 校验 0x6400 magic + 几何
alt 校验通过
  Gfx -> LFB : gfx_init_lfb(vi)
  LFB --> Gfx : 双缓冲就绪, g_scale=1
else 校验失败
  Gfx -> Gfx : 尝试 GOP 路径 / 回退 mode13h
end
@enduml
```

### **5.1.3 异常场景**
1. **VBE 控制器信息获取失败**
   a. 触发条件：int 10h AX=4F00 返回 AX≠0x004F 或 'VESA' 签名不匹配
   b. 系统行为：跳过 VBE 路径，不写 0x6400 magic，转入 GOP 或 mode13h 回退
   c. 用户感知：系统以低分辨率启动，串口日志 "[gfx] falling back to mode13h"

2. **候选列表中无满足约束的模式**
   a. 触发条件：全部模式均不满足 32bpp/LFB/DirectColor/≥640x480
   b. 系统行为：VBE 路径放弃，gfx_init 转入 GOP 路径或 mode13h 回退
   c. 用户感知：系统以 320x200 启动，功能正常但分辨率低

3. **帧缓冲物理地址越界**
   a. 触发条件：PhysBasePtr 落在未映射的内存区域
   b. 系统行为：gfx_init_lfb 校验失败，回退 mode13h
   c. 用户感知：系统以 320x200 启动，串口日志记录越界地址

4. **双缓冲内存分配失败**
   a. 触发条件：kmalloc 分配 1920×1080×4 字节后台缓冲失败（内核堆不足）
   b. 系统行为：降级到候选列表中更低分辨率模式，或回退 mode13h
   c. 用户感知：系统以可承受的分辨率启动，串口日志记录分配失败

## **5.2 UEFI GOP 原生分辨率利用**

### **5.2.1 业务规则**
1. **GOP 原生分辨率透传规则**：UEFI GOP 路径必须直接使用固件提供的原生分辨率作为帧缓冲几何，不得裁剪或降采样。
   a. 验收条件：[UEFI 固件提供 1920x1080 GOP] → [g_buf_w=1920，g_buf_h=1080，原生帧缓冲直接渲染]

2. **逻辑分辨率保持规则**：UEFI GOP 路径下逻辑分辨率必须保持 320x200 不变，g_scale = min(width/320, height/200) 向下取整，apps 零改动。
   a. 验收条件：[GOP 原生 1920x1080] → [gfx_width()=320，gfx_height()=200，g_scale=5，渲染区域 1600x1000 居中]
   b. 验收条件：[GOP 原生 2560x1440] → [g_scale=7，渲染区域 2240x1400 居中]

3. **缩放倍数下限规则**：g_scale 计算结果不得小于 1，当原生分辨率小于逻辑分辨率时钳制为 1。
   a. 验收条件：[GOP 原生 300x200] → [g_scale=1（钳制）]

4. **禁止项**：禁止在 UEFI GOP 路径下修改逻辑分辨率——该路径的 apps 零改动契约必须维持。
   a. 验收条件：[GOP 路径激活] → [所有 apps 布局与 320x200 逻辑下完全一致，仅原生清晰度提升]

### **5.2.2 交互流程**
```plantuml
@startuml
!theme plain
participant "UEFI loader" as UEFI
participant "gfx.c\ngfx_init" as Gfx

UEFI -> UEFI : 查询 GOP, 写 0x6400 (magic='GFXL')
UEFI -> Gfx : 进入内核, 调用 gfx_init()
Gfx -> Gfx : 读取 0x6400, 校验 magic='GFXL'
alt VBE magic 不匹配, GOP magic 匹配
  Gfx -> Gfx : g_scale = min(w/320, h/200)
  Gfx -> Gfx : g_buf_w/h = 原生, g_w/h = 320x200
  Gfx -> Gfx : g_off = 居中偏移
  Gfx -> Gfx : 分配原生尺寸后台缓冲
end
Gfx --> Gfx : apps 经 gfx_width()=320 布局, 绘制按 g_scale 放大
@enduml
```

### **5.2.3 异常场景**
1. **GOP 信息块 magic 不匹配**
   a. 触发条件：0x6400 处 magic ≠ 'GFXL' 且 ≠ 'VBE2'
   b. 系统行为：跳过 GOP 路径，回退 mode13h
   c. 用户感知：系统以 320x200 启动

2. **GOP 原生分辨率低于逻辑分辨率**
   a. 触发条件：GOP width<320 或 height<200
   b. 系统行为：GOP 路径放弃，回退 mode13h
   c. 用户感知：系统以 320x200 启动

## **5.3 apps 高分辨率适配**

### **5.3.1 业务规则**
1. **动态分辨率适配规则**：所有 apps 与窗口管理器必须通过 VGA_W/SCREEN_H（即 gfx_width()/gfx_height()）获取逻辑分辨率进行布局计算，禁止硬编码 320、200、640、480 等分辨率常量。
   a. 验收条件：[VBE 激活 1920x1080] → [wm.c 桌面铺满 1920x1080，任务栏贴底，无空白边缘]
   b. 验收条件：[VBE 激活 1280x720] → [wm.c 桌面铺满 1280x720，布局自动缩放]

2. **硬编码坐标修复规则**：app.c、installer.c、filemgr.c、terminal.c、devstudio.c、editor.c 中存在的硬编码坐标（如 310、150、480、FM_SIDE_W=72 等）必须替换为基于 VGA_W/SCREEN_H 的相对计算或经 theme.h 登记的命名常量。
   a. 验收条件：[VBE 1920x1080 下打开 app.c 用户管理面板] → [面板居中且不溢出屏幕边界]
   b. 验收条件：[VBE 1920x1080 下打开 filemgr] → [侧边栏与文件列表宽度按屏幕宽度比例分配，不出现 320px 假设的截断]

3. **VBE LFB 路径逻辑分辨率规则**：VBE LFB 路径下逻辑分辨率必须等于原生分辨率（g_scale=1），apps 直接在高分辨率坐标空间布局，获得真实高分辨率渲染而非放大。
   a. 验收条件：[VBE 激活 1920x1080] → [gfx_width()=1920，gfx_height()=1080，g_scale=1，控件以原生像素绘制]

4. **字体清晰度规则**：VBE LFB 高分辨率路径下字体缩放因子 (g_font_scale) 必须根据分辨率自适应，保证文本可读性——分辨率越高字体像素尺寸应相应增大，但单字符占用屏幕比例不得过大。
   a. 验收条件：[VBE 1920x1080] → [字体清晰可读，单字符高度约占屏幕高度 1/54（1080/20行），不出现 8px 原始字体在 1080p 下过小不可读]

5. **禁止项**：禁止在 VBE LFB 路径下使用 g_scale>1 放大逻辑画面——VBE 路径必须原生分辨率渲染以实现真正的非像素风清晰度。
   a. 验收条件：[VBE 1920x1080 激活] → [g_scale=1，每个逻辑像素对应一个原生像素，无块状放大]

### **5.3.2 交互流程**
```plantuml
@startuml
!theme plain
participant "wm.c / apps" as Apps
participant "vga.h" as VgaH
participant "gfx.c" as Gfx

Apps -> VgaH : 读取 VGA_W / SCREEN_H
VgaH -> Gfx : gfx_width() / gfx_height()
Gfx --> VgaH : 逻辑分辨率 (VBE=原生, GOP=320x200)
VgaH --> Apps : 动态宽度/高度
Apps -> Apps : 基于动态分辨率计算布局 (居中/边距/列宽)
Apps -> Gfx : 绘制请求 (逻辑坐标)
Gfx -> Gfx : 按 g_scale 放大 (GOP) 或直接渲染 (VBE)
Gfx -> Gfx : gfx_flip() 翻页到前台帧缓冲
@enduml
```

### **5.3.3 异常场景**
1. **控件坐标越界**
   a. 触发条件：app 使用硬编码坐标在 1920x1080 下超出屏幕边界
   b. 系统行为：gfx 原语内部裁剪越界坐标（现有 put_px/gfx_fill 已有裁剪），不崩溃但控件可能不完整
   c. 用户感知：控件部分缺失或位置异常——属适配未完成的已知问题，必须通过 5.3.1 规则 2 修复

2. **布局在低分辨率下挤压**
   a. 触发条件：动态布局计算在 320x200 下控件重叠或过小
   b. 系统行为：保持现有 320x200 布局行为不变（兼容性约束）
   c. 用户感知：低分辨率下外观与当前版本一致

## **5.4 分辨率降级与回退链**

### **5.4.1 业务规则**
1. **降级链顺序规则**：gfx_init 必须按 VBE LFB 候选择优 → UEFI GOP 原生 → mode13h 回退的顺序尝试，前一阶段失败自动进入下一阶段，禁止跳过。
   a. 验收条件：[BIOS 启动, VBE 无可用模式] → [尝试 GOP（BIOS 路径无 GOP 信息，失败）→ mode13h]
   b. 验收条件：[UEFI 启动, GOP 可用] → [VBE magic 不匹配 → GOP 激活]
   c. 验收条件：[UEFI 启动, GOP 不可用] → [mode13h 回退]

2. **降级透明性规则**：降级发生时必须经串口日志记录降级原因与最终激活模式，禁止静默降级。
   a. 验收条件：[VBE 1920x1080 设置失败，降级 1280x720] → [串口输出降级记录]
   b. 验收条件：[全部失败，回退 mode13h] → [串口输出 "[gfx] falling back to mode13h"]

3. **禁止项**：禁止在降级链中中断启动——任何显示路径失败都必须有下一级兜底，最终 mode13h 必须成功。
   a. 验收条件：[所有高分辨率路径失败] → [mode13h 320x200 成功启动，系统可用]

### **5.4.2 交互流程**
```plantuml
@startuml
!theme plain
participant "gfx_init" as Init
participant "VBE 路径" as VBE
participant "GOP 路径" as GOP
participant "mode13h" as M13

Init -> VBE : 校验 0x6400 magic='VBE2'
alt VBE 校验通过
  VBE --> Init : 激活 LFB (原生分辨率)
else VBE 失败
  Init -> GOP : 校验 0x6400 magic='GFXL'
  alt GOP 校验通过
    GOP --> Init : 激活 GOP 原生 (逻辑320x200放大)
  else GOP 失败
    Init -> M13 : gfx_init_mode13()
    M13 --> Init : 320x200x256 就绪
  end
end
@enduml
```

### **5.4.3 异常场景**
1. **全部高分辨率路径失败**
   a. 触发条件：VBE 无候选模式且 GOP 信息无效
   b. 系统行为：回退 mode13h 320x200x256
   c. 用户感知：系统以低分辨率正常启动，功能完整，串口日志记录回退

# **6. 数据约束**

## **6.1 VBE 信息块 (vbe_info_t)**
1. **magic**：必须为 0x32454256（'VBE2'），作为信息块有效性标识。
2. **width**：激活模式的水平像素数，约束 ≥640 且 ≤65535（VBE word 字段上限）。
3. **height**：激活模式的垂直像素数，约束 ≥480 且 ≤65535。
4. **pitch**：每行字节数，约束 ≥width×4（32bpp），由 VBE ModeInfoBlock BytesPerScanLine 提供。
5. **bpp**：必须为 32（本期仅支持 32bpp 真彩，不支持 16/24bpp）。
6. **format**：0=RGBX（R 在高字节），1=BGRX（B 在高字节），由 RedFieldPosition 判定。
7. **fb_addr**：帧缓冲物理地址，约束非零且落在已映射 supervisor 内存段（1GB-4GB）。

## **6.2 GOP 信息块 (gop_info_t)**
1. **magic**：必须为 0x4C584647（'GFXL'），与 VBE magic 互斥。
2. **width**：GOP 原生水平像素数，约束 ≥320。
3. **height**：GOP 原生垂直像素数，约束 ≥200。
4. **pitch**：每行字节数，约束 ≥width×4。
5. **bpp**：由 GOP 提供，本期约束 32。
6. **format**：0=RGBX，1=BGRX，由 GOP PixelFormat 映射。
7. **fb_addr**：GOP 帧缓冲物理地址，约束非零。

## **6.3 分辨率候选条目**
1. **mode_number**：VBE 模式号，用于 int 10h AX=4F02 设置。
2. **width**：模式水平像素数，约束 ≥640。
3. **height**：模式垂直像素数，约束 ≥480。
4. **bpp**：必须为 32。
5. **排序键**：按 width×height 降序，同等像素总数时优先宽高比接近 16:9 的模式。

## **6.4 gfx 运行时分辨率状态**
1. **g_w / g_h**：逻辑分辨率，VBE 路径=原生分辨率，GOP 路径=320x200，mode13h=320x200。
2. **g_buf_w / g_buf_h**：后台缓冲几何，VBE 路径=原生，GOP 路径=原生，mode13h=320x200。
3. **g_scale**：逻辑→原生缩放倍数，VBE 路径=1，GOP 路径=min(w/320,h/200)≥1，mode13h=1。
4. **g_font_scale**：字体缩放因子，必须随分辨率自适应以保证可读性。
5. **g_off_x / g_off_y**：逻辑画面在原生缓冲中的居中偏移，GOP 路径=(buf_w-w×scale)/2，其余=0。
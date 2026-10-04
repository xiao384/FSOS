# 高分辨率显示支持 (hires) — 编码任务清单

> 依据 `spec.md`（需求规格）与 `design.md`（技术设计）生成。
> 优先级分组：P1 核心（显示核心改造）→ P2 适配（UI 适配）→ P3 验证（验证与回归）。
> 目标基准：1920x1080x32 原生渲染，降级链保底 mode13h 320x200x256。

---

## 1. P1 核心：loader.asm VBE 候选列表遍历择优改造

**目标**：将 loader.asm 中硬编码匹配 640x480x32 单一模式的 VBE 探测逻辑，改造为候选列表收集→排序→择优激活的完整流程，使固件支持的最高可用分辨率（≥1920x1080 优先）被激活。

### 1.1 实现 VBE 候选模式收集
- [ ] 改造 `first/boot/loader.asm` 的 `vbe_setup` 例程（当前 `.vs_loop` 循环体约 539-568 行）：遍历 VBE 模式列表时，将原 `cmp XRes,640`/`cmp YRes,480`/`cmp BPP,32`/`cmp MemModel,6` 四重硬比较单一匹配逻辑，改为范围校验收集逻辑——对每个模式执行 int 10h AX=4F01 获取 ModeInfoBlock 到 0x7400，校验 ModeAttributes bit0（支持）+bit7（LFB）均置位、BitsPerPixel(+25)==32、MemoryModel(+27)==6（DirectColor）、XRes(+18)≥640、YRes(+20)≥480，全部通过则写入 0x7800 候选数组（每条目 8 字节：+0 mode号 word、+2 width word、+4 height word、+6 bpp byte+padding），候选计数 +1，候选上限 32 条目（0x7800-0x7900 区）
- **优先级**：P1
- **依赖任务**：无
- **文件清单**：`first/boot/loader.asm`
- **验收条件**：QEMU `-vga std` 启动时，串口日志或内存检查确认 0x7800 区写入了包含 1920x1080（及更高）的候选条目；固件仅提供 320x200x32 LFB 模式时候选数为 0（跳过该模式）
- **风险提示**：0x7800-0x7900 内存区需确认与 loader 其他数据无冲突（design.md 2.5.1 已确认空闲）；实模式 16 位段候选数组地址需 <64KB

### 1.2 实现 VBE 候选排序
- [ ] 在 `first/boot/loader.asm` 的 `vbe_setup` 中，候选收集循环（`.vs_loop`）结束后新增候选排序循环：对 0x7800 区候选数组执行选择排序，按 width×height 降序排列；同像素总数时，计算宽高比与 16:9（1.777）的偏差，偏差小者优先（优先宽屏模式）；排序复杂度 O(M²)，M≤32，≤1024 次比较
- **优先级**：P1
- **依赖任务**：1.1
- **文件清单**：`first/boot/loader.asm`
- **验收条件**：候选数组按分辨率降序排列；固件提供 2560x1440 与 1920x1080 时，2560x1440 排在首位；固件提供 1920x1080（16:9）与 1920x1200（16:10）时，1920x1080 排在首位（同像素优先 16:9）
- **风险提示**：实模式下乘法/比较需用 16 位寄存器运算，注意溢出（width×height 最大 65535×65535 超过 16 位，可改用 32 位比较或分步比较）

### 1.3 实现 VBE 候选择优激活
- [ ] 改造 `first/boot/loader.asm` 的 `vbe_setup` 中模式设置与信息块写入部分（当前约 569-604 行）：将原单模式设置改为遍历降序候选数组逐个执行 int 10h AX=4F02 设置（BX=mode_number|0x4000 LFB 标志），首个返回 AX=0x004F 的候选成功——重新执行 4F01 获取该候选完整 ModeInfoBlock（或使用候选收集阶段缓存到 0x7900-0x9900 的 ModeInfoBlock），写入 0x6400 信息块（magic='VBE2'、width、height、pitch=BytesPerScanLine、bpp=32、format 由 RedFieldPosition 判定、fb_addr=PhysBasePtr）并返回；设置失败则尝试下一候选；全部候选耗尽则不写 magic（gfx_init 自动转入 GOP/mode13h）
- **优先级**：P1
- **依赖任务**：1.1, 1.2
- **文件清单**：`first/boot/loader.asm`
- **验收条件**：固件提供 1920x1080x32 LFB 模式时激活 1920x1080，0x6400 处 magic='VBE2'、width=1920、height=1080、bpp=32；固件提供 2560x1440 与 1920x1080 时激活 2560x1440（更高优先）；固件仅提供 1280x720 时激活 1280x720（次优降级，不黑屏）；int 10h 返回 AX≠0x004F 时尝试下一候选；全部候选失败时 0x6400 magic 不为 'VBE2'
- **风险提示**：择优激活需在 4F02 成功后再次读取模式信息，建议候选收集阶段将每个合格模式的完整 ModeInfoBlock 缓存到 0x7900-0x9900（每块 256B，32 块=8KB，实模式 <64KB 可用）；4F02 失败处理需跳转到下一候选而非直接 `.vs_fail` 放弃

---

## 2. P1 核心：gfx.c gfx_init VBE 校验阈值提升

**目标**：将 gfx_init 中 VBE 路径的几何校验阈值从 ≥320x200 提升为 ≥640x480，防止低分辨率 VBE 模式误入 LFB 路径；GOP 路径保持 ≥320x200 不变。

### 2.1 提升 gfx_init VBE 校验阈值
- [ ] 修改 `first/kernel/drivers/gfx.c` 的 `gfx_init` 函数中 VBE 路径校验条件（当前约 280-282 行）：将 `width>=320 && height>=200` 改为 `width>=640 && height>=480`，同时保留 `bpp==32 && pitch>=width*4 && fb_addr!=0` 校验；GOP 路径校验条件（约 298-322 行）保持 `width>=320 && height>=200` 不变；校验失败时串口日志记录失败原因（已有 `gfx_ser_str` 机制，补充 VBE 阈值不达标的日志）
- **优先级**：P1
- **依赖任务**：1.3（loader 择优激活后 0x6400 才有有效信息块）
- **文件清单**：`first/kernel/drivers/gfx.c`
- **验收条件**：固件提供 320x200x32 LFB 模式时 VBE 校验失败（width<640），转入 GOP/mode13h；固件提供 640x480x32 LFB 模式时 VBE 校验通过，激活 LFB；GOP 路径 320x200 校验行为不变
- **风险提示**：仅修改 VBE 路径阈值，不得改动 GOP 路径阈值（spec 5.2.1 规则 4 要求 GOP 逻辑分辨率 320x200 契约不变）

---

## 3. P1 核心：gfx.c 字体缩放自适应

**目标**：将 gfx_init_lfb 中硬编码的 g_font_scale=2 改为根据激活分辨率自适应计算，保证高分辨率下文本可读性。

### 3.1 新增 compute_font_scale 函数
- [ ] 在 `first/kernel/drivers/gfx.c` 中 `gfx_init_lfb` 函数之前新增静态函数 `static int compute_font_scale(int width, int height)`：按屏高分档返回缩放因子——height≥1080 返回 4（8×4=32px，1080/32≈33 行）、height≥800 返回 3（8×3=24px，800/24≈33 行）、height≥600 返回 2（8×2=16px，600/16≈37 行）、height≥480 返回 2（8×2=16px，480/16=30 行）、其余返回 1（320x200 等，8px 原始）；保证返回值 ≥1
- **优先级**：P1
- **依赖任务**：无（纯计算函数，可独立实现）
- **文件清单**：`first/kernel/drivers/gfx.c`
- **验收条件**：compute_font_scale(1920,1080)==4；compute_font_scale(1280,720)==3；compute_font_scale(640,480)==2；compute_font_scale(320,200)==1；函数对任意 width>0 && height>0 输入返回 ≥1
- **风险提示**：无（纯计算函数，无副作用）

### 3.2 gfx_init_lfb 调用 compute_font_scale 替代硬编码
- [ ] 修改 `first/kernel/drivers/gfx.c` 的 `gfx_init_lfb` 函数中 g_font_scale 赋值行（当前约 254 行）：将 `g_font_scale = 2` 改为 `g_font_scale = compute_font_scale(g_w, g_h)`；GOP 路径（gfx_init 中 GOP 分支）保持 `g_font_scale = g_scale` 不变；mode13h 路径保持 `g_font_scale = 1` 不变
- **优先级**：P1
- **依赖任务**：3.1, 2.1
- **文件清单**：`first/kernel/drivers/gfx.c`
- **验收条件**：VBE 激活 1920x1080 后 g_font_scale==4，串口日志确认；VBE 激活 640x480 后 g_font_scale==2；GOP 路径 g_font_scale==g_scale 不变；mode13h 路径 g_font_scale==1 不变
- **风险提示**：不得改动 GOP/mode13h 路径的 g_font_scale 赋值（兼容性约束）

---

## 4. P1 核心：gfx.c 双缓冲容量预检

**目标**：在 gfx_init_lfb 中增加 kmalloc 失败处理，防止 1920×1080×4≈8.3MB 后台缓冲分配失败时崩溃，失败则回退 mode13h。

### 4.1 实现 gfx_init_lfb 缓冲分配失败检测与回退
- [ ] 修改 `first/kernel/drivers/gfx.c` 的 `gfx_init_lfb` 函数中 `gfx_setup_backbuffer` 调用后（当前约 255 行）：检测 g_back==NULL，若分配失败则串口日志输出 `[gfx] LFB backbuffer alloc failed, size=` 及缓冲尺寸，不激活 LFB 路径（返回失败信号给 gfx_init，或通过 g_back==NULL 让 gfx_init 继续尝试 GOP/mode13h）；首期实现可选简化：分配失败直接回退 mode13h（spec 5.1.3 异常场景 4 允许）
- **优先级**：P1
- **依赖任务**：2.1（gfx_init 阈值提升后才能正确进入 LFB 路径）
- **文件清单**：`first/kernel/drivers/gfx.c`
- **验收条件**：内核堆充足时 1920x1080 后台缓冲分配成功，g_back 非 NULL，LFB 路径正常激活；模拟 kmalloc 失败时串口日志记录分配失败，系统回退 mode13h 不崩溃；mode13h 路径 320×200×1=64KB 必定可分配
- **风险提示**：需确认 gfx_init_lfb 的返回值/失败传播机制——当前可能为 void 返回，需改为可传播失败（返回 int 或通过 g_back==NULL 检测）；design.md 2.4.4 建议首期简化为分配失败直接回退 mode13h

---

## 5. P2 适配：theme.h THEME_SCALE 宏引入

**目标**：在 theme.h 中引入 THEME_SCALE 缩放因子宏，使视觉参数（圆角、间距、阴影等）能根据分辨率档位缩放，高分辨率下视觉占比合理。

### 5.1 新增 THEME_SCALE 宏与视觉参数缩放
- [ ] 在 `first/user/theme.h` 中新增 `#define THEME_SCALE (gfx_font_scale())` 宏（基于当前字体缩放因子，VBE 1920x1080 下为 4、640x480 下为 2、320x200 下为 1）；将固定 px 视觉参数改为缩放形式——`RADIUS_WINDOW`、`GRID_UNIT`、`SHADOW_OFF` 等改为 `BASE值 * THEME_SCALE / 2` 形式（保持 320x200 下 THEME_SCALE==1 时视觉与当前一致）；评估编译期档位选择替代方案（`#if HIRES_TIER >= 2`）以避免运行时开销，若性能可接受则采用运行时缩放
- **优先级**：P2
- **依赖任务**：3.2（compute_font_scale 生效后 THEME_SCALE 才有正确值）
- **文件清单**：`first/user/theme.h`，可能涉及 `first/kernel/drivers/gfx.h`（gfx_font_scale 声明）
- **验收条件**：320x200 下 THEME_SCALE==1，视觉参数值与当前版本一致；1920x1080 下 THEME_SCALE==4，圆角/间距/阴影按比例放大；所有引用 theme.h 视觉参数的代码编译通过
- **风险提示**：将编译期常量变为运行时表达式可能影响性能（原编译期折叠消失），需评估所有引用点；design.md 2.2.2 建议评估编译期档位选择替代方案

---

## 6. P2 适配：wm.c 布局参数动态化

**目标**：将 wm.c 中硬编码的 TASKBAR_H、TITLE_H、窗口初始坐标、标题栏宽度等布局参数改为基于 SCREEN_W/SCREEN_H 或 THEME_SCALE 的动态计算，使桌面在高分辨率下布局合理。

### 6.1 TASKBAR_H 与 TITLE_H 动态化
- [ ] 修改 `first/user/wm.c` 中 `#define TASKBAR_H 20`（约 39 行）和 `#define TITLE_H 18`（约 41 行）：改为基于 SCREEN_H 或 THEME_SCALE 的动态值，如 `#define TASKBAR_H (TASKBAR_H_BASE * THEME_SCALE / 2)`（TASKBAR_H_BASE=20）和 `#define TITLE_H (TITLE_H_BASE * THEME_SCALE / 2)`（TITLE_H_BASE=18），保证 320x200 下值与当前一致（20/18）
- **优先级**：P2
- **依赖任务**：5.1（THEME_SCALE 宏就绪）
- **文件清单**：`first/user/wm.c`, `first/user/theme.h`
- **验收条件**：320x200 下 TASKBAR_H==20、TITLE_H==18（与当前一致）；1920x1080 下 TASKBAR_H/TITLE_H 按比例放大（如 TASKBAR_H==40），任务栏贴底无空白
- **风险提示**：TASKBAR_H 用于多处布局计算，改为运行时表达式后需确认所有引用点编译通过

### 6.2 窗口初始坐标动态化
- [ ] 修改 `first/user/wm.c` 中 app_t 数组初始化的窗口初始坐标 `{126,16,184,140}`（约 106 行）：改为基于 SCREEN_W/SCREEN_H 的居中计算，如 `{(VGA_W-init_w)/2, (SCREEN_H-TASKBAR_H-init_h)/2, init_w, init_h}`（init_w/init_h 为基准窗口尺寸，可经 theme.h 登记），保证 320x200 下坐标与当前一致
- **优先级**：P2
- **依赖任务**：6.1（TASKBAR_H 动态化后才能正确计算垂直居中）
- **文件清单**：`first/user/wm.c`, `first/user/theme.h`
- **验收条件**：320x200 下窗口初始坐标与当前 `{126,16,184,140}` 一致；1920x1080 下窗口居中显示，不溢出屏幕
- **风险提示**：窗口几何为运行时可变状态（最大化/拖动），初始值需适配分辨率但运行时由用户操作改变；需保持 320x200 下计算结果与原硬编码值一致

### 6.3 wm.c 标题栏宽度硬编码替换
- [ ] 修改 `first/user/wm.c` 中标题栏宽度硬编码 `300`（约 973-974 行）：改为基于 VGA_W 的动态计算，如 `VGA_W - 10` 或经 theme.h 登记的缩放值，保证 320x200 下值与当前一致
- **优先级**：P2
- **依赖任务**：5.1
- **文件清单**：`first/user/wm.c`
- **验收条件**：320x200 下标题栏宽度与当前一致；1920x1080 下标题栏宽度按屏幕宽度适配，不出现固定 300px 的截断
- **风险提示**：需确认该 300 值的具体语义（标题栏最大宽度？固定宽度？）后再选择替换策略

---

## 7. P2 适配：app.c 硬编码坐标替换

**目标**：替换 app.c 中 4 处硬编码坐标（用户面板居中、欢迎信息垂直居中、角色列坐标、另一面板居中），使应用在高分辨率下布局正确。

### 7.1 替换 app.c 用户面板居中坐标
- [ ] 修改 `first/user/app.c` 中用户面板坐标 `180,18,310,150`（约 54-55 行）：改为基于 VGA_W/SCREEN_H 的居中计算，如面板宽度 pw、高度 ph，`x=(VGA_W-pw)/2`、`y=ty`、`x2=(VGA_W+pw)/2`、`y2=ty+ph`（ty 为基于 SCREEN_H 的垂直偏移），保证 320x200 下坐标与当前一致
- **优先级**：P2
- **依赖任务**：6.1（TASKBAR_H 动态化）
- **文件清单**：`first/user/app.c`
- **验收条件**：320x200 下面板坐标与当前 `180,18,310,150` 一致；1920x1080 下面板居中且不溢出屏幕边界
- **风险提示**：需确认面板宽度/高度的基准值，可经 theme.h 登记为命名常量

### 7.2 替换 app.c 欢迎信息垂直居中坐标
- [ ] 修改 `first/user/app.c` 中欢迎信息垂直坐标 `40`（约 148 行）：改为基于 SCREEN_H 的垂直居中计算，如 `(SCREEN_H-th)/2`（th 为欢迎信息文本块高度），保证 320x200 下值与当前 40 一致
- **优先级**：P2
- **依赖任务**：6.1
- **文件清单**：`first/user/app.c`
- **验收条件**：320x200 下坐标==40；1920x1080 下欢迎信息垂直居中
- **风险提示**：th（文本块高度）需根据字体缩放计算，可能依赖 g_font_scale

### 7.3 替换 app.c 角色列坐标
- [ ] 修改 `first/user/app.c` 中角色列坐标 `150`（约 233 行）：改为基于 VGA_W 的列坐标计算，如 `col_x`（基于 VGA_W 的列坐标，如 `VGA_W - 边距 - 列宽`），保证 320x200 下值与当前 150 一致
- **优先级**：P2
- **依赖任务**：6.1
- **文件清单**：`first/user/app.c`
- **验收条件**：320x200 下坐标==150；1920x1080 下角色列位置合理，不溢出
- **风险提示**：需确认角色列的布局语义（固定右边距？比例分配？）后选择替换策略

### 7.4 替换 app.c 另一面板居中坐标
- [ ] 修改 `first/user/app.c` 中另一面板坐标 `200,18,310,150`（约 238-239 行）：改为基于 VGA_W/SCREEN_H 的居中计算，与 7.1 策略一致，保证 320x200 下坐标与当前一致
- **优先级**：P2
- **依赖任务**：7.1（同一面板布局策略）
- **文件清单**：`first/user/app.c`
- **验收条件**：320x200 下面板坐标与当前 `200,18,310,150` 一致；1920x1080 下面板居中且不溢出
- **风险提示**：与 7.1 共用面板布局策略，建议提取公共计算函数或 theme.h 宏

---

## 8. P2 适配：installer.c 硬编码坐标替换

**目标**：替换 installer.c 中安装向导控件的硬编码坐标，使安装向导在高分辨率下布局正确。

### 8.1 替换 installer.c 安装向导控件坐标
- [ ] 修改 `first/user/installer.c` 中安装向导控件坐标 `40,50,150` 和 `150,165,70`（约 294-301 行）：改为基于 VGA_W/SCREEN_H 的相对坐标计算，如居中 `(VGA_W-w)/2`、垂直偏移基于 SCREEN_H 比例，保证 320x200 下坐标与当前一致
- **优先级**：P2
- **依赖任务**：6.1
- **文件清单**：`first/user/installer.c`
- **验收条件**：320x200 下控件坐标与当前一致；1920x1080 下安装向导控件居中、不溢出、布局合理
- **风险提示**：安装向导有多个步骤界面，需逐步骤确认坐标替换后布局正确

---

## 9. P2 适配：filemgr.c 硬编码坐标替换

**目标**：替换 filemgr.c 中 FM_SIDE_W 侧边栏宽度硬编码和高度假设，使文件管理器在高分辨率下布局正确。

### 9.1 替换 filemgr.c FM_SIDE_W 侧边栏宽度
- [ ] 修改 `first/user/filemgr.c` 中 `FM_SIDE_W=72`（约 23 行）：改为基于 VGA_W 的动态计算，如 `FM_SIDE_W = VGA_W / 4`（或经 theme.h 登记为可缩放宏 `FM_SIDE_W_BASE * THEME_SCALE / 2`），保证 320x200 下值与当前 72 一致（320/4=80，接近 72，可微调基准值或采用 `VGA_W * 72 / 320` 比例计算）
- **优先级**：P2
- **依赖任务**：5.1, 6.1
- **文件清单**：`first/user/filemgr.c`, `first/user/theme.h`
- **验收条件**：320x200 下 FM_SIDE_W==72（或接近且布局正确）；1920x1080 下侧边栏宽度按屏幕宽度比例分配，不出现固定 72px 的截断
- **风险提示**：FM_SIDE_W 为编译期常量，改为运行时表达式后需确认所有引用点编译通过；建议采用 `VGA_W * 72 / 320` 比例计算保证 320x200 下严格一致

### 9.2 替换 filemgr.c 高度假设
- [ ] 修改 `first/user/filemgr.c` 中高度假设 `200`（约 412 行）：改为基于 SCREEN_H 的动态计算，如 `SCREEN_H - TASKBAR_H` 或 `SCREEN_H` 相关计算，保证 320x200 下值与当前一致
- **优先级**：P2
- **依赖任务**：6.1, 9.1
- **文件清单**：`first/user/filemgr.c`
- **验收条件**：320x200 下高度与当前一致；1920x1080 下文件列表高度按屏幕高度适配，不出现固定 200px 的截断
- **风险提示**：需确认该 200 值的具体语义（屏幕高度假设？文件列表高度？）后再选择替换策略

---

## 10. P2 适配：terminal.c 硬编码坐标替换

**目标**：替换 terminal.c 中标题栏高度相关硬编码，使终端在高分辨率下布局正确。

### 10.1 替换 terminal.c 标题栏高度硬编码
- [ ] 修改 `first/user/terminal.c` 中标题栏高度相关硬编码 `13`（约 154-155 行）：改为基于 TITLE_H 的动态计算，如 `TITLE_H - 5` 或动态值，保证 320x200 下值与当前 13 一致（TITLE_H==18 时 18-5=13）
- **优先级**：P2
- **依赖任务**：6.1（TITLE_H 动态化）
- **文件清单**：`first/user/terminal.c`
- **验收条件**：320x200 下值==13；1920x1080 下标题栏高度按 TITLE_H 缩放
- **风险提示**：需确认该 13 值的具体语义（标题栏内边距？文本基线？）后再选择替换策略

---

## 11. P2 适配：devstudio.c 缓冲区上限替换

**目标**：替换 devstudio.c 中缓冲区上限硬编码 480，使缓冲区在高分辨率下容量充足。

### 11.1 替换 devstudio.c 缓冲区上限
- [ ] 修改 `first/user/devstudio.c` 中缓冲区上限 `480`（约 184-185 行）：改为基于 SCREEN_H 的动态值，如 `SCREEN_H * 2` 或足够大的命名常量（经 theme.h 登记），保证 320x200 下值与当前 480 一致（200*2=400，接近 480，可微调或采用 `SCREEN_H * 480 / 200` 比例计算）
- **优先级**：P2
- **依赖任务**：5.1
- **文件清单**：`first/user/devstudio.c`
- **验收条件**：320x200 下缓冲区上限与当前 480 一致（或接近且功能正常）；1920x1080 下缓冲区容量充足，不溢出
- **风险提示**：该 480 为缓冲区上限而非坐标，需确认其用途（行缓冲？历史缓冲？）后选择替换策略；采用 `SCREEN_H * 480 / 200` 比例计算可保证 320x200 下严格一致

---

## 12. P2 适配：editor.c 缓冲区上限替换

**目标**：替换 editor.c 中缓冲区上限硬编码 480，使编辑器缓冲区在高分辨率下容量充足。

### 12.1 替换 editor.c 缓冲区上限
- [ ] 修改 `first/user/editor.c` 中缓冲区上限 `480`（约 159 行）：改为基于 SCREEN_H 的动态值，策略与 11.1 一致，保证 320x200 下值与当前 480 一致
- **优先级**：P2
- **依赖任务**：5.1
- **文件清单**：`first/user/editor.c`
- **验收条件**：320x200 下缓冲区上限与当前 480 一致；1920x1080 下缓冲区容量充足，不溢出
- **风险提示**：与 11.1 共用替换策略，建议提取公共宏到 theme.h

---

## 13. P3 验证：QEMU/Bochs 高分辨率验证

**目标**：在 QEMU/Bochs 模拟环境下验证 VBE 候选择优、次优降级、全部失败回退三种场景。

### 13.1 验证 VBE 1920x1080 激活
- [ ] 使用 QEMU `-vga std -m 256`（或配置 VBE 模式列表含 1920x1080 的选项）启动 FSOS，验证串口日志输出 `[gfx] activating LFB path`（或类似）、gfx_width()==1920、gfx_height()==1080、g_scale==1、g_font_scale==4，桌面铺满 1920x1080 无空白边缘
- **优先级**：P3
- **依赖任务**：1.3, 2.1, 3.2, 4.1, 6.1, 6.2, 7.1-7.4, 8.1, 9.1-9.2, 10.1, 11.1, 12.1（P1+P2 全部完成）
- **文件清单**：无代码改动，验证脚本 `first/tools/fsos.py`
- **验收条件**：QEMU 串口日志确认 1920x1080 激活；桌面渲染无空白、无溢出；gfx_flip 翻页正常无卡顿
- **风险提示**：QEMU 默认 `-vga std` 可能不提供 1920x1080 VBE 模式，需使用 `-vga virtio` 或 Bochs `vbe` 选项配置高分辨率；若 QEMU 无法提供可改用 UEFI GOP 路径验证

### 13.2 验证 VBE 次优降级
- [ ] 配置 QEMU 仅提供 1280x720x32 LFB 模式（或通过 Bochs 配置限制模式列表），启动 FSOS，验证激活 1280x720（次优降级，不黑屏），串口日志记录降级，gfx_width()==1280、gfx_height()==720
- **优先级**：P3
- **依赖任务**：13.1
- **文件清单**：无代码改动
- **验收条件**：激活 1280x720，不黑屏；串口日志记录降级原因；桌面布局自动缩放
- **风险提示**：需确认 QEMU/Bochs 支持限制 VBE 模式列表的配置方式

### 13.3 验证 VBE 全部失败回退 mode13h
- [ ] 使用 QEMU `-vga cirrus`（无 32bpp LFB 模式）启动 FSOS，验证 VBE 候选列表为空，回退 mode13h 320x200x256，串口日志输出 `[gfx] falling back to mode13h`，系统以 320x200 正常启动功能完整
- **优先级**：P3
- **依赖任务**：13.1
- **文件清单**：无代码改动
- **验收条件**：回退 mode13h 320x200x256；串口日志记录回退；系统功能完整可用
- **风险提示**：需确认 `-vga cirrus` 确实不提供 32bpp LFB 模式

---

## 14. P3 验证：GOP 路径兼容性验证

**目标**：验证 UEFI GOP 路径在分辨率提升后行为不变，逻辑分辨率 320x200、g_scale 放大、apps 零改动的既有契约保持。

### 14.1 验证 GOP 路径逻辑分辨率与缩放不变
- [ ] 使用 UEFI 启动 + GOP 1920x1080（QEMU OVMF 或 Bochs UEFI）启动 FSOS，验证 gfx_width()==320、gfx_height()==200、g_scale==5（min(1920/320,1080/200)=min(6,5)=5）、g_font_scale==g_scale==5，apps 布局与当前 320x200 逻辑下完全一致，仅原生清晰度提升；验证 GOP 2560x1440 时 g_scale==7（min(2560/320,1440/200)=min(8,7)=7）
- **优先级**：P3
- **依赖任务**：13.1（P1+P2 完成后验证）
- **文件清单**：无代码改动
- **验收条件**：GOP 1920x1080 下 gfx_width()==320、g_scale==5；GOP 2560x1440 下 g_scale==7；apps 布局与当前版本一致；渲染区域居中（g_off_x/g_off_y 非 0）
- **风险提示**：GOP 路径代码不得改动（spec 5.2.1 规则 4），若行为变化说明 P1/P2 改动误伤 GOP 路径

---

## 15. P3 验证：低分辨率兼容性回归

**目标**：验证 320x200 mode13h 和 640x480 VBE 路径下，apps 动态布局外观与当前版本一致，无回归。

### 15.1 验证 320x200 mode13h 外观一致性
- [ ] 使用 mode13h 回退路径启动 FSOS（QEMU `-vga cirrus` 或强制 mode13h），验证桌面、窗口、任务栏、各 app 外观与当前版本完全一致——TASKBAR_H==20、TITLE_H==18、窗口初始坐标 {126,16,184,140}、app.c 面板坐标 180,18,310,150 等，无布局变化
- **优先级**：P3
- **依赖任务**：13.3
- **文件清单**：无代码改动
- **验收条件**：320x200 下所有布局参数与当前版本一致；无控件重叠、溢出、错位
- **风险提示**：所有动态计算在 320x200 下必须与原硬编码值严格一致（design.md 2.6.2 兼容性风险），如 `(VGA_W-w)/2` 在 320 下等于原居中值

### 15.2 验证 640x480 VBE 路径外观合理性
- [ ] 使用 QEMU 配置 VBE 640x480x32 LFB 模式启动 FSOS，验证 gfx_width()==640、gfx_height()==480、g_font_scale==2，桌面铺满 640x480，布局合理（介于 320x200 与 1920x1080 之间的过渡状态）
- **优先级**：P3
- **依赖任务**：13.1
- **文件清单**：无代码改动
- **验收条件**：640x480 下桌面铺满、布局合理；g_font_scale==2 字体清晰可读
- **风险提示**：640x480 为 VBE 路径最低分辨率，需确认候选列表包含该模式且能正确激活

---

## 16. P3 验证：构建与运行验证

**目标**：确认所有改动后构建无错误、运行验证通过、单测全绿。

### 16.1 构建验证
- [ ] 执行 `python first/tools/fsos.py build`，确认编译无错误/警告；特别检查 loader.asm 汇编无语法错误、gfx.c C 编译无隐式声明/类型错误、theme.h/wm.c/apps 宏展开正确
- **优先级**：P3
- **依赖任务**：1.1-1.3, 2.1, 3.1-3.2, 4.1, 5.1, 6.1-6.3, 7.1-7.4, 8.1, 9.1-9.2, 10.1, 11.1, 12.1（全部代码改动完成）
- **文件清单**：无代码改动，构建脚本 `first/tools/fsos.py`
- **验收条件**：`python first/tools/fsos.py build` 退出码 0，无错误/警告输出
- **风险提示**：loader.asm 实模式 16 位汇编需确认 NASM 语法正确；theme.h 运行时宏展开可能触发编译器警告

### 16.2 运行验证
- [ ] 执行 `python first/tools/fsos.py verify --timeout 25 --no-gdb`，确认验证通过；特别验证启动阶段无崩溃、gfx_init 串口日志正常、桌面渲染无异常
- **优先级**：P3
- **依赖任务**：16.1
- **文件清单**：无代码改动，验证脚本 `first/tools/fsos.py`
- **验收条件**：`python first/tools/fsos.py verify --timeout 25 --no-gdb` 退出码 0，验证通过
- **风险提示**：验证脚本可能使用默认 QEMU 配置，需确认该配置能触发高分辨率路径或至少不回归

### 16.3 单测全绿验证
- [ ] 执行 `first/tools/tests/` 下全部 41 个单测，确认全绿；特别关注 gfx 相关单测（若有）和布局相关单测（若有）无回归
- **优先级**：P3
- **依赖任务**：16.1
- **文件清单**：`first/tools/tests/`
- **验收条件**：41 个单测全部通过，无失败/错误
- **风险提示**：若单测覆盖 gfx_init/gfx_init_lfb 内部逻辑，compute_font_scale 新增和阈值提升可能触发单测调整

---

## 17. P3 验证：代码审查与设计回顾

**目标**：最终验证确保交付质量，设计与实现一致性核对，变更范围确认。

### 17.1 关键代码审查
- [ ] 审查 `first/boot/loader.asm` VBE 候选择优改造：确认候选收集约束完整（32bpp+LFB+DirectColor+≥640x480）、排序正确（降序+16:9 优先）、择优激活失败处理正确（尝试下一候选）、0x7800-0x9900 内存区无冲突
- [ ] 审查 `first/kernel/drivers/gfx.c` 改动：确认 VBE 校验阈值提升（≥640x480）、compute_font_scale 算法正确、gfx_init_lfb 缓冲预检失败回退正确、GOP/mode13h 路径未误改
- [ ] 审查 `first/user/theme.h` 和 `first/user/wm.c` 改动：确认 THEME_SCALE 宏正确、TASKBAR_H/TITLE_H/窗口初始坐标动态化在 320x200 下与原值一致
- [ ] 审查 `first/user/app.c`、`installer.c`、`filemgr.c`、`terminal.c`、`devstudio.c`、`editor.c` 改动：确认 12 处硬编码坐标全部替换、320x200 下与原值一致
- **优先级**：P3
- **依赖任务**：16.1, 16.2, 16.3
- **文件清单**：全部改动文件
- **验收条件**：关键代码审查无问题；所有 320x200 下动态计算值与原硬编码值一致；GOP/mode13h 路径行为不变
- **风险提示**：逐文件审查 + 1920x1080 下逐 app 手动验证 + QEMU 自动化验证（design.md 2.6.1 风险缓解）

### 17.2 设计与实现一致性核对
- [ ] 核对 spec.md 5.1-5.4 全部业务规则与验收条件在实现中是否覆盖；核对 design.md 2.1-2.5 全部设计决策在实现中是否落地；确认无遗漏需求或设计偏离
- **优先级**：P3
- **依赖任务**：17.1
- **文件清单**：`.codeartsdoer/specs/hires/spec.md`, `.codeartsdoer/specs/hires/design.md`, 全部改动文件
- **验收条件**：spec.md 全部业务规则覆盖；design.md 全部设计决策落地；无遗漏或偏离
- **风险提示**：特别关注 spec 5.1.1 规则 5（禁止硬编码单一目标分辨率）、5.3.1 规则 5（禁止 VBE 路径 g_scale>1）、5.4.1 规则 3（禁止降级链中断启动）等禁止项

### 17.3 变更范围最终确认
- [ ] 确认变更文件清单：`first/boot/loader.asm`、`first/kernel/drivers/gfx.c`、`first/user/theme.h`、`first/user/wm.c`、`first/user/app.c`、`first/user/installer.c`、`first/user/filemgr.c`、`first/user/terminal.c`、`first/user/devstudio.c`、`first/user/editor.c`；确认无意外文件改动；确认变更已提交（如用户要求）
- **优先级**：P3
- **依赖任务**：17.1, 17.2
- **文件清单**：全部改动文件
- **验收条件**：变更文件清单与预期一致；无意外改动；git diff 确认改动范围合理
- **风险提示**：确认无调试代码/临时注释残留；确认无未提交改动遗漏
# 编码任务规划：settings_login_fix（设置功能 + 登录修复）

> 本文档基于 `.codeartsdoer/specs/settings_login_fix/spec.md`（337 行）与 `design.md`（848 行）生成，将增量设计方案分解为可执行、可验收的编码任务。
>
> **任务依赖总览**：
> - 第 1 组（基础设施）为根任务，被第 3/4/5 组依赖
> - 第 2 组（登录修复）独立，可与第 1 组并行
> - 第 3 组（引导扩展）依赖 1.1（sysconf 字段）
> - 第 4 组（显示器分类）依赖 1.1 + 1.2
> - 第 5 组（修改密码）依赖 1.3
> - 第 6/7 组（验证/审查）依赖全部实现任务
>
> **修改文件清单**：`gfx.h` / `gfx.c` / `sysconf.h` / `sysconf.c` / `user.c` / `wm.c` / `settings.c` / `loader.asm`
>
> **不修改文件**：`app.c` / `user.h` / `settings.h` / `wm.h` / `layout.h`

---

## 1. 基础设施：持久化扩展与图形模式表接口

> 为上层设置面板提供数据源与持久化能力。本组任务无外部依赖，可立即开始；其中 1.1/1.2/1.3 三者相互独立，可并行开发。

### 1.1 扩展 sysconf_t 结构体支持分辨率偏好持久化

- [ ] 在 `first/kernel/core/sysconf.h` 的 `sysconf_t` 结构体中，于 `dev_app` 字段之后、`pad` 字段之前新增 4 个字段：`uint16_t disp_w`（宽度偏好，0=未设置）、`uint16_t disp_h`（高度偏好，0=未设置）、`uint8_t disp_bpp`（位深偏好，0=未设置，否则 32/16）、`uint8_t disp_pad`（对齐保留），并将 `pad[483]` 缩减为 `pad[477]`，保证结构体总大小仍为 512 字节
- [ ] 在 `first/kernel/core/sysconf.h` 新增 4 个接口声明：`void sysconf_set_disp(uint16_t w, uint16_t h, uint8_t bpp)`、`uint16_t sysconf_disp_w(void)`、`uint16_t sysconf_disp_h(void)`、`uint8_t sysconf_disp_bpp(void)`
- [ ] 在 `first/kernel/core/sysconf.c` 实现 `sysconf_set_disp`：仅修改内存中 `g_cfg.disp_w/h/bpp`，不自动落盘（由调用方显式调 `sysconf_save`）
- [ ] 在 `first/kernel/core/sysconf.c` 实现三个访问器 `sysconf_disp_w/h/bpp`，返回 `g_cfg` 对应字段
- [ ] 验证：旧 sysconf 扇区（magic `PSFC` 校验通过）被新代码加载后，`disp_w/h/bpp` 读出 0（语义"未设置，沿用引导默认"），既有字段 `theme/wallpaper/hostname` 等值不变

**验收标准**：结构体大小 512 字节不变；既有字段偏移不变；新字段默认 0；`sysconf_set_disp(1280,720,32)` 后 `sysconf_disp_w()==1280` 且未调 `sysconf_save` 前重启配置回 0。

### 1.2 新增图形模式表查询接口并初始化模式表

- [ ] 在 `first/kernel/drivers/gfx.h` 新增常量 `GFX_MODE_TABLE_ADDR`（值为 0x6500）、`GFX_MODE_COUNT_ADDR`（值为 0x6600）、`GFX_MODE_MAX`（值为 32）
- [ ] 在 `first/kernel/drivers/gfx.h` 新增 `gfx_mode_t` 结构体（字段：`uint16_t mode_id`、`uint16_t width`、`uint16_t height`、`uint8_t bpp`、`uint8_t reserved`）
- [ ] 在 `first/kernel/drivers/gfx.h` 新增 4 个接口声明：`int gfx_mode_count(void)`、`int gfx_mode_get(int idx, gfx_mode_t* out)`、`int gfx_mode_current(void)`、`int gfx_mode_runtime_switchable(void)`
- [ ] 在 `first/kernel/drivers/gfx.c` 新增文件静态变量 `g_mode_table[GFX_MODE_MAX]` 与 `g_mode_count`（初值 0）
- [ ] 在 `first/kernel/drivers/gfx.c` 新增内部函数 `gfx_mode_table_init`：在 `gfx_init` 早期（LFB 路径激活后、首次绘制前）从物理地址 `GFX_MODE_COUNT_ADDR`（0x6600）读取计数、从 `GFX_MODE_TABLE_ADDR`（0x6500）读取候选列表拷贝到 `g_mode_table`，计数钳制到 `[0, GFX_MODE_MAX]`；mode13h 回退路径下保持 `g_mode_count=0`
- [ ] 在 `first/kernel/drivers/gfx.c` 的 `gfx_init` 中调用 `gfx_mode_table_init`（仅在 LFB 路径下调用，mode13h 路径跳过）
- [ ] 在 `first/kernel/drivers/gfx.c` 实现 `gfx_mode_count`：返回 `g_mode_count`
- [ ] 在 `first/kernel/drivers/gfx.c` 实现 `gfx_mode_get`：`idx` 越界（`<0` 或 `>=g_mode_count`）返回 -1，否则拷贝 `g_mode_table[idx]` 到 `out` 返回 0
- [ ] 在 `first/kernel/drivers/gfx.c` 实现 `gfx_mode_current`：遍历 `g_mode_table`，匹配当前 `g_w`/`g_h`/`g_bpp`，返回匹配索引；无匹配或列表为空返回 -1
- [ ] 在 `first/kernel/drivers/gfx.c` 实现 `gfx_mode_runtime_switchable`：固定返回 0（长模式物理约束，保留接口供未来扩展）

**验收标准**：`gfx_init` 后 `gfx_mode_count()` 返回 loader 探测的候选数（≤32）；`gfx_mode_get` 越界返回 -1；`gfx_mode_current()` 返回当前模式索引；mode13h 路径下 `gfx_mode_count()==0`。

### 1.3 增强 user_save 原子性（写记录区→回读校验→写超级块）

- [ ] 在 `first/kernel/core/user.c` 的 `user_save` 函数中，将原有"先写超级块（LBA 6000）再写记录区（LBA 6001）"的顺序调整为"先写记录区（LBA 6001）→ 回读校验 → 再写超级块（LBA 6000）"三步
- [ ] 在写记录区后增加回读校验：使用临时缓冲 `ata_read_sectors(USER_REC_LBA, 1, tmp)` 读回，与内存中 `g_users` 按字节比较；若校验失败则不写超级块，直接返回错误码（保持旧密码不变）
- [ ] 校验通过后再写超级块，超级块写入失败返回错误码
- [ ] 验证：正常路径下 `user_save` 返回 0 且磁盘记录区与超级块均更新；模拟记录区回读不一致时 `user_save` 返回非 0 且超级块未更新（旧密码保留）

**验收标准**：`user_save` 成功后 `user_verify` 立即对新密码通过、对旧密码失败；中途异常时旧密码保持不变（满足 spec 4.2.2 原子持久化）。

---

## 2. 登录进入桌面缺陷修复

> 独立任务，与第 1 组无依赖，可并行开发。修复点最小化，仅改 `wm.c` 一个函数。

### 2.1 在 wm_session_reset 中复位事件处理器退出标志

- [ ] 在 `first/user/wm.c` 的 `wm_session_reset` 函数（第 674-687 行）中，于 `g_wm_quit=0` 复位之后追加三行复位：`g_ev_quit = 0;`、`g_ev_skip = 0;`、`g_ev_key_dirty = 0;`
- [ ] 在三行复位之后追加串口日志输出：调用 `gfx_ser_str("[wm] session reset: ev_quit=0 ev_skip=0\n")`（满足 spec 4.4.2 标志可追溯性）
- [ ] 验证：`g_ev_quit`/`g_ev_skip`/`g_ev_key_dirty` 是 `wm.c` 文件静态变量（第 778-780 行），复位在 `wm_session_reset` 内部完成，覆盖所有进入桌面入口（登录后、自动登录、主菜单按 G 三者均经 `wm_demo_run`→`wm_session_reset`）

**验收标准**：经历"登录→进桌面→启动应用触发退出（g_ev_quit=1）→回登录→再登录"循环后，第二次登录成功立即进入桌面，不因遗留 `g_ev_quit=1` 在主循环第 1007 行 `break` 而瞬间退回登录界面；串口日志可见 `[wm] session reset: ev_quit=0 ev_skip=0`。

---

## 3. 引导阶段扩展：候选列表传递与偏好优先激活

> 依赖 1.1（sysconf 字段 disp_w/disp_h 已定义，引导阶段按偏移读取）。本组两个子任务串行：3.1 先传递列表，3.2 再读取偏好。

### 3.1 将 VBE 候选模式列表传递到内核可访问的固定物理区域

- [ ] 在 `first/boot/loader.asm` 的 `vbe_setup` 末尾（激活模式信息写入 0x6400 之后），将候选列表（每项 8 字节：mode_id uint16 + width uint16 + height uint16 + bpp uint8 + reserved uint8）从实模式低内存 0x7800 复制到物理地址 0x6500，最多 32 项
- [ ] 在 `first/boot/loader.asm` 将候选计数写入物理地址 0x6600（uint16）
- [ ] 验证：进入长模式后 `gfx_mode_table_init` 能从 0x6500/0x6600 正确读到候选列表与计数；0x6400-0x6FFF 区域在引导后未被内核显式使用，固定物理地址传递不冲突

**验收标准**：内核启动后 `gfx_mode_count()` 返回的候选数与 loader 阶段 0x77FF 计数一致；`gfx_mode_get` 取出的 width/height/bpp 与 loader 探测值一致。

### 3.2 引导阶段读取分辨率偏好并优先激活匹配候选

- [ ] 在 `first/boot/loader.asm` 新增实模式子程序 `load_disp_pref`：通过 INT 13h AH=02h 读取 LBA 6020（CHS 转换与 loader 既有读盘代码几何参数一致）一扇区到临时缓冲 0x7600
- [ ] 在 `load_disp_pref` 中校验 `dword [0x7600] == 0x50434653`（magic `PSFC`），不匹配则返回无偏好（dx:ax=0）
- [ ] 在 `load_disp_pref` 中读取 `[0x7600+24]`（disp_w，uint16）与 `[0x7600+26]`（disp_h，uint16），任一为 0 返回无偏好
- [ ] 在 `first/boot/loader.asm` 的 `vbe_setup` 排序后、激活前调用 `load_disp_pref`：若偏好 width×height 匹配某候选（width 与 height 均相等），将该候选与候选数组首项交换，使其优先被激活；无匹配则沿用现有降序择优
- [ ] 验证：sysconf 中保存 `disp_w=1280/disp_h=720` 后重启，loader 优先激活 1280×720 候选；sysconf 中 `disp_w=0` 时沿用默认降序择优

**验收标准**：用户在设置面板保存分辨率偏好后重启，系统以所保存的分辨率启动；未保存偏好时启动行为与修改前一致。

---

## 4. 设置面板：显示器分类（分辨率选择）

> 依赖 1.1（sysconf_set_disp/sysconf_save）+ 1.2（gfx_mode_count/get/current）。三个子任务串行：先绘制，再键盘，再鼠标。

### 4.1 实现显示器分类绘制（列表 + 当前模式标记 + 只读降级）

- [ ] 在 `first/user/settings.c` 顶部新增文件静态变量 `static int g_disp_sel = 0;`（当前选中模式索引）与 `static const char* g_disp_msg = 0;`（操作提示）
- [ ] 在 `first/user/settings.c` 的 `settings_draw` 函数 `switch(g_category)` 中新增 `case 1`（显示器）分支，替换原 `default` 占位
- [ ] case 1 绘制逻辑：调用 `gfx_mode_count()`；若返回 0（mode13h 回退或列表为空），走只读分支——显示当前 `gfx_width()×gfx_height()×32` 文本 + 提示"当前模式不可切换"，不绘制可选列表
- [ ] case 1 可切换分支：循环 `gfx_mode_get(i, &m)` 绘制每项 "m.width × m.height × m.bpp" 文本；调用 `gfx_mode_current()` 标记当前模式为"●当前"；`g_disp_sel` 对应项高亮（使用 `accent` 主题色填充圆角背景）
- [ ] case 1 底部绘制 `g_disp_msg` 提示文本（如"已保存，重启后生效"/"切换失败，已恢复"/"已是当前分辨率"）
- [ ] 验证：进入"设置→显示器"分类，面板列出可用分辨率且包含当前模式；当前模式有"●当前"标记；mode13h 路径下只读展示不报错

**验收标准**：满足 spec 5.1.1 规则 1（可用模式来源）+ 规则 2（当前模式标识）+ 5.1.3 异常 1/4（硬件不支持/列表为空降级）。

### 4.2 实现显示器分类键盘交互（选择 + 确认 + 取消）

- [ ] 在 `first/user/settings.c` 的 `settings_on_key` 函数中新增 `case 1`（显示器）分支处理：当 `g_category==1` 时优先处理 Up/Down/Enter，未命中再回退到外层 Esc/分类切换逻辑
- [ ] case 1 Up 键：`g_disp_sel` 减 1，钳制到 `[0, gfx_mode_count()-1]`，返回 1（事件已消费）
- [ ] case 1 Down 键：`g_disp_sel` 加 1，钳制到 `[0, gfx_mode_count()-1]`，返回 1
- [ ] case 1 Enter 键：若 `gfx_mode_count()==0` 返回 1（只读无操作）；若 `g_disp_sel == gfx_mode_current()` 设置 `g_disp_msg="已是当前分辨率"`；否则调用 `gfx_mode_get(g_disp_sel, &m)` 取模式，调用 `sysconf_set_disp(m.width, m.height, m.bpp)` + `sysconf_save()`，保存成功设置 `g_disp_msg="已保存，重启后生效"`，保存失败设置 `g_disp_msg="保存失败，重启后恢复默认"`
- [ ] case 1 Esc 键：由外层 `settings_on_key` 既有逻辑关闭面板（不在此处额外处理），分辨率不变（满足 spec 5.1.1 规则 5 取消保留）
- [ ] 验证：Up/Down 选择不越界；Enter 确认后 sysconf 落盘且提示重启生效；Esc 取消后分辨率与画面无变化

**验收标准**：满足 spec 5.1.1 规则 3（切换生效，物理约束下降级为持久化+重启生效提示）+ 规则 4（持久化）+ 规则 5（取消保留）+ 5.1.3 异常 3（持久化失败提示）。

### 4.3 实现显示器分类鼠标交互（命中测试）

- [ ] 在 `first/user/settings.c` 的 `settings_on_mouse` 函数中新增 `case 1`（显示器）分支处理：当 `g_category==1` 时进行列表项命中测试
- [ ] case 1 命中测试：根据 `settings_draw` 中列表项的几何布局（每项行高 24px，起始 y 偏移）计算鼠标点击落在哪一项，命中则设置 `g_disp_sel` 为该项索引，返回 1
- [ ] case 1 双击或单击已选中项：等价于按 Enter，触发 sysconf 持久化与提示
- [ ] case 1 只读分支（`gfx_mode_count()==0`）：鼠标点击无操作，返回 1（消费事件避免穿透）
- [ ] 验证：鼠标点击列表项切换 `g_disp_sel`；双击触发保存；只读模式下点击不报错

**验收标准**：鼠标交互与键盘交互行为一致；只读模式下鼠标点击不崩溃。

---

## 5. 设置面板：用户分类（修改密码）

> 依赖 1.3（user_save 原子性）+ 既有 `user_verify`/`user_setpass`。三个子任务串行：先绘制，再键盘，再鼠标。复用既有 `user_verify(g_session, pass)`/`user_setpass(g_session, pass)`/`user_save()`。

### 5.1 实现用户分类绘制（修改密码按钮 + 三步状态机 UI）

- [ ] 在 `first/user/settings.c` 顶部新增文件静态变量：`static int g_pw_step = 0;`（0=IDLE 1=OLD 2=NEW 3=CONFIRM 4=DONE）、`static char g_pw_old[16]; static int g_pw_old_len = 0;`、`static char g_pw_new[16]; static int g_pw_new_len = 0;`、`static char g_pw_confirm[16]; static int g_pw_confirm_len = 0;`、`static const char* g_pw_msg = 0;`
- [ ] 在 `first/user/settings.c` 的 `settings_draw` 函数 `switch(g_category)` 中新增 `case 4`（用户）分支，替换原 `default` 占位
- [ ] case 4 绘制逻辑：显示"当前用户：`user_session_name()`"（调用既有接口获取当前会话用户名）；显示"修改密码"按钮（圆角矩形 + 文本）
- [ ] case 4 按 `g_pw_step` 绘制三个掩码输入框：`g_pw_step>=1` 显示"当前密码"输入框（渲染 `g_pw_old_len` 个星号）、`g_pw_step>=2` 显示"新密码"输入框（渲染 `g_pw_new_len` 个星号）、`g_pw_step>=3` 显示"确认密码"输入框（渲染 `g_pw_confirm_len` 个星号）；`g_pw_step==4` 显示"密码已修改"完成提示
- [ ] case 4 底部绘制 `g_pw_msg` 提示文本（"当前密码错误"/"两次输入不一致"/"密码长度需为 1-14 字符"/"已修改"/"修改失败"）
- [ ] 验证：进入"设置→用户"分类，显示当前用户名与修改密码按钮；点击按钮后显示当前密码输入框；三个输入框均以星号掩码显示，无明文

**验收标准**：满足 spec 5.2.1 规则 5（掩码显示）+ 状态机 UI 完整呈现。

### 5.2 实现用户分类键盘交互（状态机推进 + 校验链）

- [ ] 在 `first/user/settings.c` 的 `settings_on_key` 函数中新增 `case 4`（用户）分支处理：当 `g_category==4` 且 `g_pw_step>0` 时优先处理字符输入/BS/Enter/Esc，未命中再回退到外层分类切换
- [ ] case 4 字符输入（ASCII 32-126 可打印）：按 `g_pw_step` 分发到对应缓冲（1→g_pw_old、2→g_pw_new、3→g_pw_confirm），长度上限 14（`len < 14` 才追加），追加后对应 `len++`，返回 1
- [ ] case 4 BS 键（退格）：按 `g_pw_step` 删除对应缓冲末尾字符，`len > 0` 时 `len--`，返回 1
- [ ] case 4 Enter 键：按 `g_pw_step` 推进状态机——`step==1`（OLD）调用 `user_verify(g_session, g_pw_old)`，成功 `g_pw_step=2`，失败 `g_pw_msg="当前密码错误"` 保持 step=1；`step==2`（NEW）`g_pw_step=3`；`step==3`（CONFIRM）执行三重校验：`g_pw_new_len < 1` 提示"密码长度需为 1-14 字符"、`g_pw_new_len > 14` 同提示、`strcmp(g_pw_new, g_pw_confirm)!=0` 提示"两次输入不一致"，三重校验全过则调用 `user_setpass(g_session, g_pw_new)` + `user_save()`，成功 `g_pw_step=4` + `g_pw_msg="已修改"`，失败 `g_pw_msg="修改失败"` 且不调 `user_setpass`；`step==4`（DONE）清空三个缓冲（`g_pw_old[0]=g_pw_new[0]=g_pw_confirm[0]='\0'`，三个 len 归零）+ `g_pw_step=0` + `g_pw_msg=0`
- [ ] case 4 Esc 键：`g_pw_step>0` 时清空三个缓冲 + `g_pw_step=0` + `g_pw_msg=0`，返回 1（取消回 IDLE）；`g_pw_step==0` 由外层关闭面板
- [ ] 验证：旧密码错误时停留 step=1 且原密码不变；两次不一致时停留 step=3 且原密码不变；长度非法时停留 step=3 且原密码不变；全部校验通过后 `user_verify(g_session, new_pass)==0` 且 `user_verify(g_session, old_pass)!=0`

**验收标准**：满足 spec 5.2.1 规则 1（入口鉴权）+ 规则 2（两次一致）+ 规则 3（最小长度）+ 规则 4（最大长度）+ 规则 6（持久化生效）+ 规则 7（失败不变）+ 规则 8（禁止明文日志，日志仅记录"verify ok"/"setpass ok"/"save ok"）。

### 5.3 实现用户分类鼠标交互（按钮命中 + 输入框焦点）

- [ ] 在 `first/user/settings.c` 的 `settings_on_mouse` 函数中新增 `case 4`（用户）分支处理：当 `g_category==4` 时进行命中测试
- [ ] case 4 命中"修改密码"按钮：`g_pw_step==0` 时点击设置 `g_pw_step=1`，返回 1
- [ ] case 4 命中输入框：根据 `settings_draw` 中三个输入框的几何布局计算点击落在哪个框，仅当前步（`g_pw_step` 对应的框）可输入，其他框点击无操作，返回 1
- [ ] case 4 `g_pw_step==4`（DONE）时任意点击：等价于按任意键，清空缓冲回 IDLE
- [ ] 验证：鼠标点击"修改密码"按钮进入 step=1；点击非当前步输入框无操作；DONE 状态点击回 IDLE

**验收标准**：鼠标交互与键盘交互行为一致；非当前步输入框不可输入。

---

## 6. 集成构建与端到端验证

> 依赖全部实现任务（1-5）完成。先构建，再端到端验证，再回归验证。

### 6.1 构建验证

- [ ] 执行构建命令 `python first/tools/fsos.py build`，确认无编译错误、无链接错误
- [ ] 检查 `sysconf_t` 结构体大小为 512 字节（可通过 `_Static_assert(sizeof(sysconf_t)==512, ...)` 或构建后检查符号表）
- [ ] 检查新增接口（`gfx_mode_count/get/current/runtime_switchable`、`sysconf_set_disp/disp_w/disp_h/disp_bpp`）符号均已导出
- [ ] 修复构建过程中出现的所有警告与错误

**验收标准**：构建成功，零错误零警告（与既有构建标准一致）。

### 6.2 端到端功能验证

- [ ] 执行验证命令 `python first/tools/fsos.py verify --timeout 25 --no-gdb`，确认系统正常启动并进入桌面
- [ ] 验证登录修复：在 QEMU 中执行"登录→进桌面→启动应用触发退出→回登录→再登录"循环 5 次，每次都成功进入桌面（满足 spec 5.3.1 规则 3 重复一致性）
- [ ] 验证自动登录路径：`PSBX_AUTO_DESKTOP=1` 下开机自动进桌面，不闪退回登录（满足 spec 5.3.3 异常 3）
- [ ] 验证显示器分类：打开"设置→显示器"，确认列出可用分辨率且当前模式有"●当前"标记；选择新分辨率按 Enter，提示"已保存，重启后生效"；重启后系统以新分辨率启动
- [ ] 验证修改密码：打开"设置→用户"→修改密码，输入错误旧密码提示"当前密码错误"；输入正确旧密码 + 不一致新密码提示"两次输入不一致"；输入正确旧密码 + 一致新密码提示"已修改"；注销后用新密码登录成功、用旧密码登录失败
- [ ] 验证串口日志：修改密码与桌面会话复位过程中串口日志可见操作结果，且不含任何密码明文

**验收标准**：spec 5.1/5.2/5.3 全部验收条件在 QEMU 端到端验证通过。

### 6.3 回归验证（不破坏既有功能）

- [ ] 验证既有设置面板 6 个分类（外观/声音/网络/应用/系统/安全）行为不变：外观显示主题/模糊/动画，安全显示沙盒策略，其余 4 个仍走 default 占位
- [ ] 验证既有登录界面交互不变：用户列表选择、密码掩码输入、错误密码提示"密码错误"并停留登录界面（满足 spec 5.3.1 规则 5）
- [ ] 验证既有用户账户兼容：默认账户 admin/admin、guest/guest 可正常登录；旧用户库（magic `USR1`）可被正常读取
- [ ] 验证既有 sysconf 字段兼容：旧 sysconf 扇区（magic `PSFC`）被新代码加载后 theme/wallpaper/hostname/dev_app 值不变
- [ ] 验证既有进入桌面路径：主菜单按 G 进桌面、自动登录进桌面两条路径均正常（满足 spec 5.3.1 规则 4 多入口一致）
- [ ] 验证 mode13h 回退路径：`gfx_init_mode13` 路径下设置面板显示器分类只读展示，不报错不崩溃（满足 spec 4.2.5.5）

**验收标准**：spec 4.2.5 兼容性全部子项验证通过，既有功能无回归。

---

## 7. 代码审查与设计回顾

> 依赖全部实现与验证任务完成。

### 7.1 关键代码审查

- [ ] 审查 `wm.c` wm_session_reset 修复：确认三行复位位置正确（在 `g_wm_quit=0` 之后）、串口日志在复位之后输出、不影响既有 `g_wm_quit`/`g_force_redraw` 等复位
- [ ] 审查 `sysconf.h` 结构体扩展：确认 `disp_w/h/bpp/pad` 字段位置在 `dev_app` 之后、`pad[477]` 长度正确、总大小 512 字节、既有字段偏移不变
- [ ] 审查 `gfx.c` 模式表接口：确认 `gfx_mode_table_init` 在 `gfx_init` 早期调用、mode13h 路径跳过、`gfx_mode_get` 越界返回 -1、`gfx_mode_current` 匹配逻辑正确
- [ ] 审查 `user.c` user_save 原子性：确认顺序为"写记录区→回读校验→写超级块"、回读校验失败不写超级块
- [ ] 审查 `settings.c` 修改密码状态机：确认任一校验失败不调 `user_setpass`（满足 spec 5.2.1 规则 7）、DONE 状态清空三个缓冲防止密码残留、日志不含密码明文
- [ ] 审查 `loader.asm` 偏好读取：确认 `load_disp_pref` 的 CHS 转换与既有读盘代码一致、magic 校验、偏移 24/26 读取正确

**验收标准**：所有审查项通过，无遗漏修复点。

### 7.2 设计与实现一致性核对

- [ ] 核对 design.md 2.6 实现落点清单：8 个文件的修改类型与实际变更一致（gfx.h/gfx.c 新增、sysconf.h 修改+新增、sysconf.c 新增、settings.c 修改、wm.c 修改、loader.asm 修改、user.c 修改）
- [ ] 核对 design.md 2.7 验收映射：spec 全部验收条件均有对应实现落点
- [ ] 核对不修改文件清单：确认 `app.c`/`user.h`/`settings.h`/`wm.h`/`layout.h` 未被修改

**验收标准**：设计与实现完全一致，无偏离。

### 7.3 变更范围最终确认

- [ ] 确认变更文件清单：`first/kernel/drivers/gfx.h`、`first/kernel/drivers/gfx.c`、`first/kernel/core/sysconf.h`、`first/kernel/core/sysconf.c`、`first/kernel/core/user.c`、`first/user/wm.c`、`first/user/settings.c`、`first/boot/loader.asm` 共 8 个文件
- [ ] 确认每个文件变更行数与变更内容摘要
- [ ] 确认无意外文件被修改（通过 `git diff --stat` 核对）
- [ ] 记录未通过项的跟进措施（若有）

**验收标准**：变更范围与设计文档一致，无意外变更。

---

**文档结束**。共 7 个主任务、21 个子任务，覆盖 spec.md 全部 6 章需求与 design.md 全部设计要点。任务按依赖关系排序，第 1/2 组可并行启动，第 3/4/5 组在依赖就绪后可并行，第 6/7 组在全部实现完成后串行执行。
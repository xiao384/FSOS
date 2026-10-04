# 设计文档：settings_login_fix（设置功能 + 登录修复）

> 本文档基于 `.codeartsdoer/specs/settings_login_fix/spec.md`（337 行）生成，将需求转化为可落地的增量架构设计。所有引用的代码位置均精确到文件与行号，匹配度评估以"接口契约 / 业务规则 / 约束条件"三维度为依据。

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 设置面板侧边栏分类（外观/显示器/声音/网络/用户/应用/系统/安全 8 类） | `settings.c` 已实现 8 类侧边栏 + 上下键切换 + Esc 关闭 | `first/user/settings.c:17-20,117-123` | 100% |
| 设置面板"外观"分类展示主题模式/模糊分级/动画开关 | `settings.c` case 0 已完整绘制 | `first/user/settings.c:51-64` | 100% |
| 设置面板"安全"分类展示沙盒策略 | `settings.c` case 7 已完整绘制 CPU/内存/磁盘/网络/白黑名单 | `first/user/settings.c:65-110` | 100% |
| 登录界面用户列表选择 + 密码掩码输入 + 回车鉴权 | `app.c` `screen_login` 已实现事件驱动登录，含鼠标点击/键盘双通道 | `first/user/app.c:288-378` | 100% |
| 登录鉴权调用 `user_verify` | `app.c` 在键盘回车与鼠标点击登录按钮两处均调用 `user_verify(sel, pass)` | `first/user/app.c:340,356` | 100% |
| 用户账户存储（加载/保存/增删/改密/验证） | `user.c` 已实现 `user_init/save/add/remove/rename/setpass/setrole/verify` 全套 | `first/kernel/core/user.c:59-161` | 100% |
| 密码掩码回显（星号） | `app.c` `draw_login_list` 已将密码渲染为 `stars[]='*'` | `first/user/app.c:217-219` | 100% |
| 系统配置持久化（sysconf，含 magic 校验与默认回退） | `sysconf.c` 已实现 `sysconf_load/save` + magic `PSFC` + 默认配置初始化 | `first/kernel/core/sysconf.c:8-36` | 100% |
| VBE 候选模式列表收集（引导阶段） | `loader.asm` `vbe_setup` 已遍历 VBE 模式列表，收集 32bpp+LFB+≥640×480 候选至 0x7800，按像素降序排序 | `first/boot/loader.asm:553-716` | 75% |
| 当前激活模式信息块传递给内核 | `loader.asm` 将激活模式的 width/height/pitch/bpp/fb_addr 写入物理 0x6400，`gfx.c` `gfx_init` 读取并激活 LFB 路径 | `first/boot/loader.asm:747-759`、`first/kernel/drivers/gfx.c:359-382` | 100% |
| 桌面会话进入前重置窗口/焦点/布局 | `wm.c` `wm_session_reset` 在 `wm_demo_run` 入口被调用，销毁残留窗口、重置焦点/拖动/开始菜单/上下文菜单/`g_wm_quit` | `first/user/wm.c:674-687,971` | 75% |

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 设置面板"显示器"分类展示可用分辨率列表 + 当前模式标记 | `settings.c` case 1（显示器）当前走 `default` 分支仅显示分类名 | 缺少：可用模式列表数据源、列表渲染、当前模式高亮、只读降级 | 新增 `gfx_mode_list/count/current` 接口；`settings.c` case 1 增加列表绘制与命中测试；`settings_on_key/on_mouse` 增加分辨率选项交互 |
| 设置面板"用户"分类展示修改密码入口 | `settings.c` case 4（用户）当前走 `default` 分支仅显示分类名 | 缺少：修改密码按钮、三步式密码输入流程、校验提示 | `settings.c` case 4 增加"修改密码"按钮与状态机；复用 `user_verify`/`user_setpass`/`user_save`；新增掩码输入辅助 |
| 分辨率偏好持久化 | `sysconf_t` 已有 `pad[483]` 预留空间但未用 | 差异：需在 `sysconf_t` 中新增 `disp_w/disp_h/disp_bpp` 字段而不破坏既有字段布局 | 扩展 `sysconf.h` 结构体（消耗 `pad` 空间，保持总大小 512 字节不变）；`sysconf_load` 默认值置 0（表示"未设置，沿用引导默认"） |
| VBE 候选模式列表传递给内核 | `loader.asm` 已收集候选至实模式低内存 0x7800，但未传递给内核数据区；进入长模式后该区域可能被覆盖 | 差异：内核无法安全访问 0x7800；需在引导阶段将候选列表复制到一处长模式可访问的固定物理区域，或由 `gfx.c` 在 `gfx_init` 早期从 0x7800 抢救式拷贝到内核堆 | 在 `loader.asm` 将候选列表（mode 号 + width + height + bpp）追加写入 0x6400 之后的固定偏移（如 0x6500，最多 32 项 × 8 字节 = 256 字节）；`gfx.c` 新增 `gfx_mode_table_init` 在 `gfx_init` 早期从 0x6500 拷贝到内核静态数组 |
| 引导阶段优先激活用户偏好分辨率 | `loader.asm` `vbe_setup` 当前按像素降序择优，未读取磁盘偏好 | 差异：引导阶段尚无 ATA 驱动，无法读盘；需由 loader 读取 LBA_SYSCONF 扇区解析偏好 | 在 `loader.asm` `vbe_setup` 排序后、激活前，调用一段实模式 ATA 读扇区代码读取 LBA 6020，解析 `disp_w/disp_h`，若匹配某候选则优先激活该候选；否则沿用现有降序择优 |
| 桌面会话进入前复位 `g_ev_quit` | `wm_session_reset` 已复位 `g_wm_quit` 但**遗漏** `g_ev_quit`/`g_ev_skip`/`g_ev_key_dirty` | 差异：`g_ev_quit` 在 `wm_demo_run` 主循环第 1007 行被检测，若上一会话遗留 1，新会话首帧即 `break` 退出——这正是 spec 5.3.1 根因 | 在 `wm_session_reset` 中追加 `g_ev_quit=0; g_ev_skip=0; g_ev_key_dirty=0;` 三行复位 |

### 1.1.3 需要新增的功能或接口

按业务模块分组：

**A. 图形子系统模式表接口（`gfx.c`/`gfx.h`）**
- `gfx_mode_count(void) -> int`：返回可用模式数（0 表示只读/不可切换）
- `gfx_mode_get(int idx, gfx_mode_t* out) -> int`：按索引取模式（width/height/bpp/mode_id）
- `gfx_mode_current(int* idx) -> int`：返回当前模式索引（-1 表示当前模式不在列表中）
- `gfx_mode_runtime_switchable(void) -> int`：运行时是否支持硬件切换（长模式下固定返回 0；保留接口供未来实模式回调桥扩展）
- 依赖：`loader.asm` 传递的模式表（0x6500）、`gfx_init` 早期拷贝

**B. 设置面板显示器分类（`settings.c`）**
- 内部状态：`g_disp_sel`（当前选中索引）、`g_disp_msg`（操作提示）
- 渲染：列表项绘制 + 当前模式标记（"●"或"当前"标签）+ 只读降级提示
- 交互：上/下选择、回车确认切换、Esc 取消
- 切换流程：写入 sysconf → 提示"已保存，重启后生效"（因运行时硬件切换不可用）

**C. 设置面板用户分类修改密码（`settings.c`）**
- 内部状态机：`g_pw_step`（0=未启动 / 1=输入旧密码 / 2=输入新密码 / 3=确认新密码 / 4=完成提示）
- 内部缓冲：`g_pw_old[16]`、`g_pw_new[16]`、`g_pw_confirm[16]` 及对应长度
- 校验链：旧密码 `user_verify` → 新密码长度 1-14 → 两次一致 → `user_setpass` + `user_save`
- 提示：按失败原因分别提示"当前密码错误"/"两次输入不一致"/"密码长度需为 1-14 字符"/"已修改"/"修改失败"

**D. 桌面退出标志复位（`wm.c`）**
- 修改 `wm_session_reset`：追加三行复位 `g_ev_quit`/`g_ev_skip`/`g_ev_key_dirty`
- 串口日志：复位时输出 `[wm] session reset: ev_quit=0 ev_skip=0`（满足 spec 4.4.2 可追溯性）

**E. 引导阶段偏好读取（`loader.asm`）**
- 新增实模式子程序 `load_disp_pref`：通过 INT 13h 读 LBA 6020 一扇区到 0x7600，校验 magic `PSFC`，提取 `disp_w`/`disp_h`
- 在 `vbe_setup` 排序后、激活前调用，若偏好匹配某候选则将该候选置于激活首位

## 1.2 存量功能详细分析

### 1.2.1 `settings.c` 设置面板框架

**接口契约**：
- `settings_open/close/is_open/draw/on_key/on_mouse` 六个入口，由 `wm.c` 在桌面会话中按"设置"应用注册后调用
- `draw(x,y,w,h)` 接收外层分配的矩形区域，内部按 `sw=w/3` 划分侧边栏与内容区
- `on_key/on_mouse` 返回 1 表示事件被消费，0 表示未处理

**业务规则**：
- 全局状态 `g_open`（是否打开）、`g_category`（当前分类 0-7）
- 分类数组硬编码 8 项，`N_CATEGORY=8`
- 键盘：Esc 关闭、Up/Down 切换分类；鼠标：当前为空实现（`return 0`）

**约束**：
- 绘制直接写 `gfx` 后台缓冲，**不调用 `gfx_flip`**——由 `wm.c` 合成器统一翻页
- 主题色通过 `theme_get_color_idx` 获取，与全局主题一致
- `default` 分支仅显示分类名，是当前所有未实现分类的占位

**扩展点**：`switch(g_category)` 的 case 1（显示器）与 case 4（用户）是预留的扩展位，当前走 default。

### 1.2.2 `app.c` 登录界面

**接口契约**：
- `screen_login(void)` 内部死循环，鉴权成功后通过 `g_session = sel; return;` 返回，由调用方 `app_run` 进入桌面
- `draw_login_list(sel, state, passlen, msg)` 渲染登录卡片，末尾调用 `gfx_flip()` 上屏（登录界面不走合成器）

**业务规则**：
- 两态状态机：`state=0` 选用户、`state=1` 输密码
- 密码缓冲 `pass[16]`，长度 `passlen`，上限 14 字符（`passlen < 14`）
- 鉴权：`user_verify(sel, pass) == 0` 成功，否则提示"密码错误"并回 `state=0`
- 事件源：`event_queue_poll_from_drivers` + `event_queue_pop`，含键盘与鼠标

**约束**：
- 登录界面直接 `gfx_flip`，不经过 `wm.c` 合成器
- `g_session` 是 `app.c` 文件静态变量，`-1` 表示未登录
- `PSBX_AUTO_DESKTOP=1` 时启动直接进桌面，注销后回登录

**与本次需求的关系**：登录界面本身**不需要改动**，spec 5.3.4 明确"错误密码不受影响"。修复点在 `wm.c` 而非 `app.c`。

### 1.2.3 `wm.c` 窗口管理器与 `g_ev_quit` 缺陷

**接口契约**：
- `wm_demo_run(void)` 是进入桌面的唯一入口，由 `app.c` 在登录成功/自动登录/主菜单按 G 三处调用
- 内部死循环，仅在 `g_wm_quit`（注销）或 `g_ev_quit`（启动应用触发退出）置位时 `break` 返回

**业务规则**：
- `g_wm_quit`：用户主动注销（`hk_logoff`/`wm_request_logoff`）时置 1
- `g_ev_quit`：开始菜单/桌面图标启动应用后置 1（`h_start_menu` 第 826 行、`h_desktop` 第 894/897 行），用于"退出桌面回主菜单启动应用"的旧语义
- `wm_session_reset` 在 `wm_demo_run` 入口被调用，复位窗口/焦点/`g_wm_quit` 等，但**遗漏 `g_ev_quit`**

**缺陷根因（与 spec 5.3.1 一致）**：
1. 用户首次登录 → `wm_demo_run` → `wm_session_reset` → `g_ev_quit` 初值 0 → 正常进桌面
2. 用户在桌面启动某应用 → `g_ev_quit=1` → `break` 退出 `wm_demo_run` → 回到 `app_run` 主循环
3. `app_run` 中 `g_session` 仍为有效值 → 再次调用 `wm_demo_run` → `wm_session_reset` 复位了 `g_wm_quit` 但**未复位 `g_ev_quit`** → 主循环第 1007 行 `if (g_ev_quit) break;` 立即退出 → 用户看到"瞬间回登录界面"
4. 该缺陷在"自动登录 + 启动应用触发退出"路径下必现

**约束**：
- `g_ev_quit` 是 `wm.c` 文件静态变量（第 778 行），外部无法直接复位
- 修复必须在 `wm_session_reset` 内部完成，覆盖所有进入桌面的入口（spec 5.3.1 规则 4）

### 1.2.4 `user.c` 用户账户

**接口契约**：
- `UserRec` 16 字节对齐数组，magic `0x55` 标记有效记录
- `user_setpass(idx, pass)` 仅修改内存，需显式 `user_save()` 落盘
- `user_verify(idx, pass)` 返回 0 成功 / -1 失败

**业务规则**：
- 密码明文存储（spec 1.4.5 明确沿用既有策略）
- `USER_PASS_SZ=15`，含 NUL，最多 14 字符
- `user_save` 写两个扇区：超级块（LBA 6000）+ 记录区（LBA 6001）

**约束**：
- `user_save` 非原子（两次 `ata_write_sectors`），若中途失败可能半写入——spec 4.2.2 要求原子性，需在 design 中通过"先写记录区再写超级块 + 写前校验"增强
- 修改密码不得变更 `role` 字段（spec 6.2.5）

### 1.2.5 `sysconf.c` 系统配置

**接口契约**：
- `sysconf_t` 总大小 512 字节（1 扇区），magic `PSFC`（0x50434653）
- `sysconf_load` 幂等（`g_loaded` 守卫），首次加载若 magic 不符则写默认配置
- `sysconf_save` 写 LBA 6020 单扇区

**业务规则**：
- 现有字段：`magic/theme/wallpaper/autostart/flags/hostname[16]/dev_app/pad[483]`
- `pad[483]` 完全未使用，可安全消耗前 6 字节存 `disp_w/disp_h/disp_bpp`（uint16+uint16+uint8+1 字节对齐）

**约束**：
- 结构体总大小必须保持 512 字节（减少 `pad` 长度补偿）
- 既有字段偏移不变（`magic` 仍 @0、`theme` 仍 @4…），保证旧 sysconf 扇区可被新代码读取（magic 校验通过即兼容）

### 1.2.6 `loader.asm` VBE 探测

**接口契约**：
- `vbe_setup` 在实模式阶段执行，收集候选至 0x7800（最多 32 项 × 8 字节），计数存 0x77FF
- 择优激活后，将激活模式信息写入 0x6400（`vbe_info_t` 布局）

**业务规则**：
- 候选过滤：32bpp + LFB（bit7）+ DirectColor（MemoryModel=6）+ ≥640×480
- 排序：像素降序，同像素优先 16:9
- 激活：逐个 `int 0x10 AX=4F02` 尝试，首个成功写信息块

**约束**：
- 实模式低内存 0x7000-0x7FFF 临时使用，进入长模式后不保证保留
- 引导阶段已有 INT 13h ATA 读盘能力（loader 早期读内核镜像即用），可复用读取 sysconf 扇区
- **关键约束**：长模式内核无法调用 `int 0x10` 切换 VBE 模式，运行时硬件切换不可行（详见 2.1.3 技术决策）

---

# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam rectangle {
    BackgroundColor #1e1e2e
    FontColor #cdd6f4
}

actor "用户" as U

rectangle "设置面板\n(settings.c)" as S {
    rectangle "显示器分类" as SD
    rectangle "用户分类\n(修改密码)" as SU
}

rectangle "图形子系统\n(gfx.c)" as GFX
rectangle "窗口管理器\n(wm.c)" as WM
rectangle "用户账户\n(user.c)" as USR
rectangle "系统配置\n(sysconf.c)" as SYSC
rectangle "登录界面\n(app.c)" as L
rectangle "引导\n(loader.asm)" as BOOT
rectangle "磁盘 (ATA)" as D

U --> S : 选择分辨率 / 修改密码
U --> L : 登录

SD --> GFX : gfx_mode_count/get/current
SD --> SYSC : sysconf()->disp_w/h, sysconf_save
SU --> USR : user_verify / user_setpass / user_save

L --> USR : user_verify
L --> WM : wm_demo_run (登录成功)

WM --> WM : wm_session_reset\n(复位 g_ev_quit)

BOOT --> D : INT 13h 读 LBA_SYSCONF
BOOT --> GFX : 写 0x6400 (激活模式)\n写 0x6500 (候选列表)
BOOT --> SYSCONF : 解析 disp_w/disp_h 偏好

GFX --> U : 渲染画面
SYSC --> D : ata_write_sectors(LBA 6020)
USR --> D : ata_write_sectors(LBA 6000/6001)
@enduml
```

**调用频率标注**：
- `settings_draw`：每帧（桌面合成器调用，约 30-60 Hz）
- `gfx_mode_count/get`：每次进入显示器分类时查询一次，结果缓存
- `user_verify`：登录时每次回车 / 修改密码时一次
- `user_save`/`sysconf_save`：仅用户确认操作时一次
- `wm_session_reset`：每次进入桌面会话时一次

### 2.1.2 服务/组件总体架构

```plantuml
@startuml
skinparam componentStyle rectangle

package "用户态 (first/user)" {
    rectangle "settings.c\n(设置面板)" as S
    rectangle "wm.c\n(窗口管理器)" as WM
    rectangle "app.c\n(登录/主循环)" as APP
}

package "内核态 (first/kernel)" {
    rectangle "gfx.c\n(图形核心)" as GFX
    rectangle "user.c\n(账户存储)" as USR
    rectangle "sysconf.c\n(系统配置)" as SYSC
    rectangle "ata.c\n(磁盘驱动)" as ATA
}

package "引导 (first/boot)" {
    rectangle "loader.asm\n(vbe_setup)" as BOOT
}

S --> GFX : gfx_mode_* 接口
S --> SYSC : sysconf() / sysconf_save
S --> USR : user_verify / user_setpass / user_save
S --> WM : (由 WM 调度 settings_draw/on_key/on_mouse)

WM --> S : settings_draw/on_key/on_mouse
WM --> GFX : gfx_* 绘制原语
WM --> APP : wm_demo_run 返回 (注销/退出)

APP --> USR : user_verify / user_get
APP --> WM : wm_demo_run

GFX --> ATA : (无直接依赖, 0x6400/0x6500 由 boot 写入)
USR --> ATA : ata_read/write_sectors
SYSC --> ATA : ata_read/write_sectors

BOOT --> ATA : INT 13h 读 LBA_SYSCONF
BOOT -down-> GFX : 写 0x6400 (vbe_info_t)\n写 0x6500 (mode_table_t)
@enduml
```

**模块职责**：
- `settings.c`：设置面板 UI 与交互逻辑（本次主要扩展点）
- `wm.c`：桌面会话生命周期管理（本次修复 `g_ev_quit` 复位）
- `gfx.c`：图形原语 + 模式表查询接口（本次新增模式表查询）
- `user.c`：账户存储（本次复用，不改）
- `sysconf.c`：系统配置持久化（本次扩展 `disp_w/h/bpp` 字段）
- `loader.asm`：引导阶段 VBE 探测 + 偏好读取（本次扩展偏好优先激活 + 候选列表传递）

**配置项及取值策略**：
- `PSBX_AUTO_DESKTOP`（`app.c:29`）：保持 1，自动登录路径同样受益于 `g_ev_quit` 复位
- `LEGACY_EVENT_LOOP`（`wm.c:954`）：保持 0，事件队列分发路径不变
- 新增 `GFX_MODE_TABLE_ADDR = 0x6500`、`GFX_MODE_MAX = 32`（gfx.h 常量）
### 2.1.3 实现设计文档

#### 2.1.3.1 关键技术决策与权衡

**决策 1：运行时硬件分辨率切换的可行性**

- **物理约束**：FSOS 内核运行在 64 位长模式，无法直接调用 BIOS `int 0x10`（VBE 模式切换需实模式）；UEFI GOP 路径下 `SetMode` 属于 runtime service，但 `ExitBootServices` 后不可用，FSOS 当前未保留 GOP runtime 指针。
- **可选方案**：
  - 方案 A（采用）：**引导阶段应用偏好 + 运行时仅展示与持久化**。用户在设置面板选择分辨率 → 写入 sysconf → 提示"重启后生效"。引导阶段 `loader.asm` 读取 sysconf 偏好，优先激活匹配的候选模式。
  - 方案 B（弃用）：引入实模式回调桥（在 0x8000 预留实模式代码，长模式 far call 回实模式调 `int 0x10`）。代价：需保存/恢复长模式状态、GDT/IDT 切换，复杂度极高，FSOS 无此基础设施。
  - 方案 C（弃用）：保留 GOP runtime 指针，调 `SetMode`。需改 UEFI loader 与 gfx_init，且仅 UEFI 路径受益，BIOS VBE 路径仍不可行，不对称。
- **选择理由**：方案 A 在两条路径（UEFI GOP / BIOS VBE）下行为一致，无新硬件依赖，与 spec 5.1.3 异常场景 1"硬件不支持运行时切换 → 只读展示 + 提示"的降级语义天然对齐。spec 5.1.1 规则 3"立即切换"在物理约束下不可达，本设计以"持久化 + 重启生效 + 明确提示"诚实降级，并在面板提示文案中明示"需重启生效"，不欺骗用户。
- **影响**：spec 5.1.1 规则 3 的"立即切换"验收条件调整为"持久化成功 + 提示重启生效"；其余规则（可用模式来源、当前模式标识、持久化、取消保留、禁止项）全部满足。

**决策 2：`g_ev_quit` 复位点选择**

- **方案**：在 `wm_session_reset` 中复位 `g_ev_quit`/`g_ev_skip`/`g_ev_key_dirty`。
- **理由**：`wm_session_reset` 已是"进入桌面前重置会话状态"的统一入口，且已被 `wm_demo_run` 在第一行（`wm.c:971`）调用，覆盖所有进入桌面的入口（登录后、自动登录、主菜单按 G 三者均经 `wm_demo_run`）。在此处复位等价于"每次进入新会话前清零退出标志"，符合 spec 5.3.1 规则 1/4。
- **不选"在 `app.c` 登录成功后复位"的理由**：`g_ev_quit` 是 `wm.c` 文件静态变量，`app.c` 无法直接访问；且 spec 5.3.1 规则 4 要求覆盖所有入口，集中在 `wm_session_reset` 最稳妥。

**决策 3：sysconf 字段扩展方式**

- **方案**：在 `sysconf_t` 中 `pad[483]` 前端消费 6 字节新增 `disp_w`（uint16）/`disp_h`（uint16）/`disp_bpp`（uint8）/`disp_pad`（uint8），`pad` 长度调整为 `[477]`，结构体总大小保持 512 字节。
- **理由**：既有字段偏移不变，旧 sysconf 扇区 magic 校验通过即可被新代码读取（`disp_w=0` 表示未设置，沿用引导默认），满足 spec 4.2.5.4 兼容性。

**决策 4：候选模式列表传递地址**

- **方案**：`loader.asm` 在写 0x6400（`vbe_info_t`，32 字节）之后，将候选列表（最多 32 项 × 8 字节 = 256 字节）写入 0x6500，计数写入 0x6600（uint16）。`gfx.c` 在 `gfx_init` 早期从 0x6500/0x6600 拷贝到内核静态数组 `g_mode_table[32]` + `g_mode_count`。
- **理由**：0x6400-0x6FFF 在引导后未被内核显式使用（内核镜像加载到高地址），固定物理地址传递最简，无需额外协议。

**决策 5：密码修改原子性**

- **方案**：`user_save` 内部顺序为"先写记录区（LBA 6001）→ 再写超级块（LBA 6000）"。读盘时若超级块 magic 不符但记录区有效，以超级块 count=0 触发 `init_default_users` 回退。
- **理由**：spec 4.2.2 要求"要么新密码完整落盘，要么旧密码不变"。先写记录区再写超级块，若中途掉电：超级块未更新 → 下次启动 magic 仍符但 count 不变 → 读到旧记录区（已新写）——存在窗口。改进：**先写记录区 → 校验回读 → 再写超级块**，回读校验失败则不写超级块，保持旧密码。本次设计采用"写记录区 → 回读校验 → 写超级块"三步。

#### 2.1.3.2 状态机：设置面板修改密码流程

```plantuml
@startuml
title 设置面板"修改密码"状态机

[*] --> PW_IDLE : 进入"用户"分类
PW_IDLE --> PW_OLD : 点击"修改密码"按钮\n(或按热键 M)
PW_OLD --> PW_OLD : 输入字符 (掩码追加)\nBS 删除
PW_OLD --> PW_NEW : Enter 提交\n[user_verify(session, old)==0]
PW_OLD --> PW_OLD : Enter 提交\n[验证失败]\n/ 提示"当前密码错误"
PW_OLD --> PW_IDLE : Esc 取消

PW_NEW --> PW_NEW : 输入字符 (掩码追加)
PW_NEW --> PW_CONFIRM : Enter 提交
PW_NEW --> PW_IDLE : Esc 取消

PW_CONFIRM --> PW_CONFIRM : 输入字符 (掩码追加)
PW_CONFIRM --> PW_DONE : Enter 提交\n[new==confirm && 1<=len<=14]\n/ user_setpass+user_save
PW_CONFIRM --> PW_CONFIRM : Enter 提交\n[new!=confirm]\n/ 提示"两次输入不一致"
PW_CONFIRM --> PW_CONFIRM : Enter 提交\n[len非法]\n/ 提示"密码长度需为 1-14 字符"
PW_CONFIRM --> PW_IDLE : Esc 取消

PW_DONE --> PW_IDLE : 任意键 / 3 秒后自动\n/ 清空缓冲

note right of PW_OLD : 旧密码缓冲 g_pw_old[16]\n长度 g_pw_old_len
note right of PW_NEW : 新密码缓冲 g_pw_new[16]\n长度 g_pw_new_len
note right of PW_CONFIRM : 确认缓冲 g_pw_confirm[16]\n长度 g_pw_confirm_len
@enduml
```

**触发条件与处理策略**：
- `PW_OLD → PW_NEW`：仅当 `user_verify(g_session, g_pw_old) == 0` 才迁移；否则停留并设置 `g_pw_msg="当前密码错误"`。
- `PW_CONFIRM → PW_DONE`：三重校验全过才迁移；任一失败停留并设置对应 `g_pw_msg`，**不调用 `user_setpass`**（满足 spec 5.2.1 规则 7 失败不变）。
- `PW_DONE → PW_IDLE`：清空三个缓冲（`g_pw_old[0]=g_pw_new[0]=g_pw_confirm[0]='\0'`，长度归零），防止密码残留在内存。

#### 2.1.3.3 状态机：设置面板分辨率选择流程

```plantuml
@startuml
title 设置面板"显示器"分类交互

[*] --> DISP_LIST : 进入"显示器"分类\n/ 查询 gfx_mode_count/get\n/ 标记 gfx_mode_current

DISP_LIST --> DISP_LIST : Up/Down 选择\n(钳制在 0..count-1)
DISP_LIST --> DISP_APPLIED : Enter 确认\n[sel != current]\n/ sysconf_set_disp(w,h,bpp)\n/ sysconf_save
DISP_LIST --> DISP_LIST : Enter 确认\n[sel == current]\n/ 提示"已是当前分辨率"
DISP_LIST --> DISP_LIST : Esc 取消\n(由外层 settings_on_key 处理关闭面板)

DISP_APPLIED --> DISP_LIST : 任意键\n/ 提示"已保存, 重启后生效"

note right of DISP_LIST : 若 gfx_mode_count()==0:\n  只读展示当前模式\n  禁用 Up/Down/Enter\n  提示"当前模式不可切换"
@enduml
```

#### 2.1.3.4 活动图：登录进入桌面（修复后）

```plantuml
@startuml
title 登录 → 进入桌面（修复后）

start
:用户在登录界面选择用户\n输入密码按回车;
:user_verify(idx, pass);
if (验证通过?) then (是)
    :g_session = idx;
    :调用 wm_demo_run();
    :wm_demo_run 入口;
    :wm_session_reset();
    :复位 g_wm_quit=0;
    :**复位 g_ev_quit=0** (修复点);
    :复位 g_ev_skip=0, g_ev_key_dirty=0;
    :销毁残留窗口, 重置布局;
    :进入桌面主循环;
    :桌面持续运行\n(不因遗留标志立即退出);
    :用户注销 / 启动应用触发退出;
    :g_wm_quit=1 或 g_ev_quit=1;
    :break 退出 wm_demo_run;
    :g_session = -1;
    :回到登录界面;
else (否)
    :提示"密码错误";
    :停留登录界面;
endif
stop
@enduml
```

**关键修复点**：`wm_session_reset` 中新增 `g_ev_quit=0` 复位，确保"任意次登录→进桌面→退出→再登录"循环中，每次进入桌面首帧 `g_ev_quit` 都为 0，主循环不会立即 `break`。

## 2.2 接口设计

### 2.2.1 总体设计

| 接口分类 | 接口名 | 所属模块 | 稳定性 | 变更类型 |
|---------|--------|---------|--------|---------|
| 图形模式查询 | `gfx_mode_count` | gfx | 稳定 | 新增 |
| 图形模式查询 | `gfx_mode_get` | gfx | 稳定 | 新增 |
| 图形模式查询 | `gfx_mode_current` | gfx | 稳定 | 新增 |
| 图形模式查询 | `gfx_mode_runtime_switchable` | gfx | 实验 | 新增 |
| 系统配置扩展 | `sysconf_set_disp` | sysconf | 稳定 | 新增 |
| 系统配置扩展 | `sysconf_disp_w/h/bpp` | sysconf | 稳定 | 新增（内联访问器） |
| 设置面板内部 | `settings_draw/on_key/on_mouse` | settings | 稳定 | 既有，扩展 case 1/4 实现 |
| 窗口管理器修复 | `wm_session_reset` | wm | 稳定 | 既有，扩展复位逻辑 |
| 用户账户 | `user_verify/setpass/save` | user | 稳定 | 既有，不改 |
| 引导扩展 | `vbe_setup` 内 `load_disp_pref` | loader | 稳定 | 新增子程序 |

**接口变更策略**：
- 所有新增接口均为**纯新增**，不修改既有接口签名，保证向后兼容
- `sysconf_t` 结构体字段扩展通过消耗 `pad` 实现，既有字段偏移不变
- `wm_session_reset` 签名不变，仅内部新增三行复位

### 2.2.2 接口清单

#### 2.2.2.1 图形模式查询接口（gfx.h / gfx.c）

**接口签名**：
```c
// 模式表项
typedef struct {
    uint16_t mode_id;    // VBE 模式号（GOP 路径下为 0xFFFF 占位）
    uint16_t width;
    uint16_t height;
    uint8_t  bpp;        // 颜色位深 (32/16)
    uint8_t  reserved;   // 对齐
} gfx_mode_t;

// 可用模式数量 (0 = 不可切换 / 只读)
int gfx_mode_count(void);

// 按索引取模式 (idx ∈ [0, count)); 返回 0 成功, -1 越界
int gfx_mode_get(int idx, gfx_mode_t* out);

// 当前模式索引 (返回 -1 表示当前模式不在列表中或列表为空)
int gfx_mode_current(void);

// 运行时是否支持硬件切换 (长模式下固定 0; 保留供未来扩展)
int gfx_mode_runtime_switchable(void);
```

**业务说明**：
- `gfx_mode_count`：返回 `g_mode_count`（`gfx_init` 早期从 0x6600 拷贝）。mode13h 回退路径下返回 0。
- `gfx_mode_get`：从内核静态数组 `g_mode_table[idx]` 拷贝到调用方缓冲。
- `gfx_mode_current`：遍历 `g_mode_table`，匹配 `g_w`/`g_h`/`g_bpp`，返回索引；无匹配返回 -1。
- `gfx_mode_runtime_switchable`：当前固定返回 0（长模式约束）。

**前置条件**：`gfx_init` 已完成（`g_mode_count` 已初始化）。

**后置条件**：纯查询接口，无副作用。

**异常映射**：越界返回 -1；空指针不检查（沿用 FSOS 既有风格，调用方负责）。

**调用示例**：
```c
int n = gfx_mode_count();
for (int i = 0; i < n; i++) {
    gfx_mode_t m;
    if (gfx_mode_get(i, &m) == 0) {
        // 渲染 "m.width x m.height x m.bpp"
    }
}
int cur = gfx_mode_current();  // 标记当前模式
```

#### 2.2.2.2 系统配置扩展接口（sysconf.h / sysconf.c）

**接口签名**：
```c
// sysconf_t 扩展字段 (在 pad 前端消费 6 字节)
typedef struct {
    uint32_t magic;
    uint8_t  theme;
    uint8_t  wallpaper;
    uint8_t  autostart;
    uint8_t  flags;
    char     hostname[16];
    uint8_t  dev_app;
    // ---- 新增: 显示分辨率偏好 ----
    uint16_t disp_w;      // 0 = 未设置, 沿用引导默认
    uint16_t disp_h;      // 0 = 未设置
    uint8_t  disp_bpp;    // 0 = 未设置, 否则 32/16
    uint8_t  disp_pad;    // 对齐保留
    // ---- 既有 pad 缩减 ----
    uint8_t  pad[477];    // 483 - 6 = 477, 总大小仍 512
} sysconf_t;

// 设置分辨率偏好 (0 表示未设置); 内部不自动 save, 由调用方调 sysconf_save
void sysconf_set_disp(uint16_t w, uint16_t h, uint8_t bpp);

// 访问器 (返回 g_cfg.disp_*)
uint16_t sysconf_disp_w(void);
uint16_t sysconf_disp_h(void);
uint8_t  sysconf_disp_bpp(void);
```

**业务说明**：
- `sysconf_set_disp`：仅修改内存 `g_cfg`，不落盘。调用方需显式 `sysconf_save()`。
- `sysconf_disp_w/h/bpp`：返回当前配置。值为 0 表示"未设置，引导沿用默认择优"。

**前置条件**：`sysconf_load` 已调用（`wm.c`/`terminal.c` 启动流程已保证）。

**后置条件**：`sysconf_set_disp` 修改内存；`sysconf_save` 写 LBA 6020 单扇区。

**异常映射**：`sysconf_save` 返回 0 成功 / 非 0 ATA 错误码。

**调用示例**：
```c
sysconf_set_disp(1280, 720, 32);
if (sysconf_save() != 0) {
    // 提示"持久化失败, 本次生效但重启后恢复默认"
}
```

#### 2.2.2.3 设置面板扩展（settings.c 内部，无新对外接口）

**对外接口不变**：`settings_open/close/is_open/draw/on_key/on_mouse` 签名保持。

**内部新增静态状态**：
```c
// 显示器分类
static int g_disp_sel = 0;          // 当前选中模式索引
static const char* g_disp_msg = 0;  // 操作提示 (临时)

// 用户分类修改密码
static int  g_pw_step = 0;          // 0=IDLE 1=OLD 2=NEW 3=CONFIRM 4=DONE
static char g_pw_old[16];    static int g_pw_old_len = 0;
static char g_pw_new[16];    static int g_pw_new_len = 0;
static char g_pw_confirm[16]; static int g_pw_confirm_len = 0;
static const char* g_pw_msg = 0;
```

**`settings_draw` 扩展**：
- `case 1`（显示器）：调用 `gfx_mode_count`；若 0 走只读分支（显示当前 `gfx_width()×gfx_height()×32` + 提示"当前模式不可切换"）；否则绘制列表，标记 `gfx_mode_current()` 为"●当前"，`g_disp_sel` 高亮。
- `case 4`（用户）：显示"当前用户：`user_session_name()`" + "修改密码"按钮；按 `g_pw_step` 绘制三个掩码输入框（已激活的显示，未到步的隐藏）+ `g_pw_msg` 提示。

**`settings_on_key` 扩展**：
- `case 1`：Up/Down 调整 `g_disp_sel`（钳制 0..count-1）；Enter 调用 `sysconf_set_disp + sysconf_save`，设置 `g_disp_msg`；Esc 由外层关闭面板。
- `case 4`：按 `g_pw_step` 分发字符到对应缓冲（32-126 可打印，BS 删除，Enter 推进状态机，Esc 回退/取消）。

**`settings_on_mouse` 扩展**：
- `case 1`：命中测试列表项 → 设置 `g_disp_sel`；双击或单击"应用"按钮 → 等价 Enter。
- `case 4`：命中"修改密码"按钮 → `g_pw_step=1`；命中输入框 → 切换焦点（仅当前步可输入）。

**前置条件**：`gfx_init`、`sysconf_load`、`user_init` 均已完成（启动流程保证）。

**后置条件**：分辨率选择写入 sysconf 并落盘；密码修改经 `user_setpass + user_save` 落盘。

**异常映射**：所有失败通过 `g_disp_msg`/`g_pw_msg` 文案提示，不抛异常。

#### 2.2.2.4 窗口管理器修复（wm.c 内部）

**`wm_session_reset` 扩展**（`wm.c:674-687`）：
```c
static void wm_session_reset(void) {
    // ... 既有逻辑 ...
    g_last_click_icon=-1; g_wm_skip=0; g_wm_quit=0; g_force_redraw=1;
    // ---- 新增: 复位事件处理器退出标志 (修复登录进桌面缺陷) ----
    g_ev_quit = 0;
    g_ev_skip = 0;
    g_ev_key_dirty = 0;
    // ---- 串口日志 (spec 4.4.2 可追溯性) ----
    gfx_ser_str("[wm] session reset: ev_quit=0 ev_skip=0\n");
    g_tip_visible=0; g_tip_until=0;
    g_wallpaper_palette_ready=0;
}
```

**业务说明**：每次进入 `wm_demo_run`（即每次进入桌面会话）前，确保三个事件处理器退出标志归零。

**前置条件**：无（`wm_session_reset` 在 `wm_demo_run` 第一行调用）。

**后置条件**：`g_ev_quit=0`，主循环首帧不会因遗留标志 `break`。

**异常映射**：无。

#### 2.2.2.5 引导阶段偏好读取（loader.asm 内部子程序）

**新增子程序 `load_disp_pref`**（实模式，INT 13h）：
- 输入：无
- 输出：`dx:ax` = 偏好 width×height（或 0 表示无偏好）
- 流程：
  1. INT 13h AH=02h 读 LBA 6020（CHS 转换：LBA 6020 → 柱面/磁头/扇区）到 0x7600
  2. 校验 `dword [0x7600] == 0x50434653`（`PSFC`）
  3. 读取 `[0x7600+24]`（`disp_w`，uint16）与 `[0x7600+26]`（`disp_h`，uint16）
  4. 若任一为 0，返回无偏好
- 在 `vbe_setup` 排序后、激活前调用：若偏好匹配某候选（width+height 均等），将该候选与候选数组首项交换，使其优先被激活。

**约束**：
- 引导阶段 ATA 读盘依赖 loader 早期已建立的 INT 13h 能力（读内核镜像同源）
- LBA 6020 的 CHS 转换需与 loader 既有读盘代码一致（几何参数已固定）

## 2.3 数据模型

### 2.3.1 设计目标

**需支持的业务场景**：
1. 设置面板查询并展示可用分辨率列表（只读或可交互）
2. 用户选择分辨率并持久化偏好
3. 引导阶段读取偏好并优先激活匹配模式
4. 用户修改密码并持久化（经旧密码鉴权）
5. 每次进入桌面会话前桌面退出标志归零

**性能/容量/扩展性目标**：
- 模式表容量：最多 32 项（与 loader 候选上限一致），足够覆盖常见硬件
- sysconf 扩展：6 字节，不增加扇区占用
- 密码缓冲：三个 16 字节缓冲（含 NUL），与既有 `pass[16]` 一致

**与存量数据兼容策略**：
- `sysconf_t`：旧扇区 magic `PSFC` 校验通过即兼容，新字段 `disp_w/h/bpp` 在旧扇区中为 0（`pad` 区原为 0），语义为"未设置"，沿用引导默认
- `UserRec`：不改结构，旧用户库直接可用
- `g_mode_table`：纯新增内核静态数组，不影响既有数据

### 2.3.2 模型实现

```plantuml
@startuml
title 核心数据模型

class GfxMode {
    + mode_id : uint16_t
    + width : uint16_t
    + height : uint16_t
    + bpp : uint8_t
    + reserved : uint8_t
}

class SysconfT {
    + magic : uint32_t
    + theme : uint8_t
    + wallpaper : uint8_t
    + autostart : uint8_t
    + flags : uint8_t
    + hostname : char[16]
    + dev_app : uint8_t
    + disp_w : uint16_t
    + disp_h : uint16_t
    + disp_bpp : uint8_t
    + disp_pad : uint8_t
    + pad : uint8_t[477]
}

class UserRec {
    + magic : uint8_t
    + role : uint8_t
    + name : char[15]
    + pass : char[15]
}

class SettingsState {
    - g_open : int
    - g_category : int
    - g_disp_sel : int
    - g_disp_msg : const char*
    - g_pw_step : int
    - g_pw_old : char[16]
    - g_pw_new : char[16]
    - g_pw_confirm : char[16]
    - g_pw_old_len : int
    - g_pw_new_len : int
    - g_pw_confirm_len : int
    - g_pw_msg : const char*
}

class WmSessionFlags {
    - g_wm_quit : int
    - g_ev_quit : int
    - g_ev_skip : int
    - g_ev_key_dirty : int
}

note bottom of WmSessionFlags
  **不变量 (修复后)**:
  进入 wm_demo_run 主循环前:
    g_ev_quit == 0
    g_ev_skip == 0
    g_wm_quit == 0
end note

GfxMode "1" o-- "0..32" GfxModeTable : g_mode_table
SysconfT "1" -- "1" SysconfSingleton : g_cfg
UserRec "1" o-- "0..16" UserStore : g_users
SettingsState "1" -- "1" SettingsSingleton : 文件静态
WmSessionFlags "1" -- "1" WmSingleton : 文件静态

@enduml
```

**对象关系**：
- `GfxMode` 聚合于 `gfx.c` 静态数组 `g_mode_table[32]`，生命周期 = 内核生命周期，`gfx_init` 早期初始化一次
- `SysconfT` 单例 `g_cfg`，生命周期 = 内核生命周期，`sysconf_load` 初始化，`sysconf_save` 持久化
- `UserRec` 聚合于 `user.c` 静态数组 `g_users[16]`，生命周期 = 内核生命周期，`user_init` 加载，`user_save` 持久化
- `SettingsState` 单例（`settings.c` 文件静态），生命周期 = 内核生命周期，但仅在面板打开时活跃
- `WmSessionFlags` 单例（`wm.c` 文件静态），生命周期 = 内核生命周期，每次 `wm_session_reset` 复位

**对象创建/销毁策略**：
- 模式表：`gfx_init` 中从物理 0x6500 一次性拷贝，之后只读
- sysconf：`sysconf_load` 一次加载，`sysconf_save` 按需写盘
- 用户库：`user_init` 一次加载，`user_save` 按需写盘
- 设置状态：`settings_open` 重置 `g_category=0`；`settings_close` 不清空密码缓冲（由 `PW_DONE → PW_IDLE` 迁移清空）
- WM 标志：`wm_session_reset` 每次进入桌面复位

**持久化策略**（不包含表结构细节）：
- `sysconf_t` → LBA 6020 单扇区（magic `PSFC`）
- `UserRec[16]` + 超级块 → LBA 6001 + LBA 6000（magic `USR1`）
- 分辨率偏好：嵌入 `sysconf_t.disp_w/h/bpp`，随 sysconf 一起落盘
- 模式表：不持久化（每次启动由 loader 重新探测）

---

## 2.4 兼容性方案

### 2.4.1 不破坏既有设置面板 6 个分类

- `settings.c` `switch(g_category)` 的 case 0（外观）、case 7（安全）**不改**
- case 2/3/5/6（声音/网络/应用/系统）仍走 `default` 占位分支，**不改**
- 仅新增 case 1（显示器）与 case 4（用户）的实现
- 侧边栏分类数组、`N_CATEGORY`、Up/Down/Esc 通用逻辑**不改**

### 2.4.2 不破坏既有登录界面

- `app.c` `screen_login`/`draw_login_list`/`screen_login_legacy` **不改**
- 错误密码仍提示"密码错误"并回 `state=0`（spec 5.3.1 规则 5）
- 登录界面事件队列、鼠标命中测试、布局测量**不改**

### 2.4.3 不破坏既有用户账户存储格式

- `UserRec` 结构体**不改**
- 默认账户 admin/admin、guest/guest **不改**
- `user_init` 加载逻辑**不改**；旧用户库 magic `USR1` 校验通过即兼容

### 2.4.4 不破坏既有进入桌面路径

- `app.c` `app_run` 中三处调用 `wm_demo_run`（自动登录、登录成功、主菜单按 G）**不改**
- 修复点在 `wm_session_reset` 内部，对所有入口统一生效（spec 5.3.1 规则 4）
- `PSBX_AUTO_DESKTOP` 保持 1，自动登录路径同样受益

### 2.4.5 不破坏既有 sysconf 字段

- `sysconf_t` 既有字段（magic/theme/wallpaper/autostart/flags/hostname/dev_app）偏移**不变**
- 仅消耗 `pad` 前 6 字节，`pad` 长度 483 → 477，总大小 512 字节不变
- 旧 sysconf 扇区 magic `PSFC` 校验通过即兼容，新字段读出 0（语义"未设置"）

### 2.4.6 mode13h 回退路径降级

- `gfx_init_mode13` 路径下 `g_mode_count=0`
- 设置面板 case 1 检测 `gfx_mode_count()==0` → 只读展示 `gfx_width()×gfx_height()×8` + 提示"当前模式不可切换"
- 不报错、不崩溃（spec 4.2.5.5）

### 2.4.7 串口日志不含密码明文

- 修改密码流程中所有日志仅记录操作结果（"verify ok"/"setpass ok"/"save ok"），**不记录密码内容**
- `wm_session_reset` 日志仅记录标志复位事实
- 满足 spec 5.2.1 规则 8 禁止项

---

## 2.5 关键技术决策汇总

| 决策 | 选项 | 选择 | 理由 |
|------|------|------|------|
| 运行时硬件分辨率切换 | A 引导偏好 / B 实模式回调桥 / C GOP runtime | A | 长模式无法调 int 0x10；A 在两条路径下行为一致，无新依赖 |
| `g_ev_quit` 复位点 | a `wm_session_reset` / b `app.c` 登录后 / c `wm_demo_run` 主循环首帧 | a | 统一入口，覆盖所有进桌面路径；`g_ev_quit` 是 wm.c 静态变量 |
| sysconf 字段扩展 | a 消耗 pad / b 新增扇区 / c 新建独立偏好文件 | a | 既有 pad 预留，零新增扇区，兼容性最佳 |
| 候选模式列表传递 | a 固定物理 0x6500 / b boot 协议结构 / c 运行时重探测 | a | 最简，无需协议，0x6500 引导后未用 |
| 密码修改原子性 | a 单扇区写 / b 写记录→回读→写超级块 / c 两阶段提交 | b | 三步保证半写入可回退；c 过度设计 |
| 修改密码鉴权 | a 复用 user_verify / b 新建鉴权接口 | a | 既有接口完全匹配需求，零新增 |
| 分辨率"立即切换"降级 | a 提示重启生效 / b 软重布局 / c 隐瞒不可切换 | a | 诚实降级，与 spec 5.1.3 异常 1 对齐 |

---

## 2.6 实现落点清单（供任务规划阶段参考）

| 文件 | 修改类型 | 涉及内容 |
|------|---------|---------|
| `first/kernel/drivers/gfx.h` | 新增 | `gfx_mode_t` 结构体 + 4 个查询接口声明 + `GFX_MODE_TABLE_ADDR`/`GFX_MODE_MAX` 常量 |
| `first/kernel/drivers/gfx.c` | 新增 | `g_mode_table[32]`/`g_mode_count` 静态变量 + `gfx_mode_table_init`（在 `gfx_init` 早期从 0x6500 拷贝）+ 4 个查询接口实现 |
| `first/kernel/core/sysconf.h` | 修改 | `sysconf_t` 新增 `disp_w/disp_h/disp_bpp/disp_pad` 字段，`pad` 缩为 `[477]` + 新增 `sysconf_set_disp`/`sysconf_disp_w/h/bpp` 声明 |
| `first/kernel/core/sysconf.c` | 新增 | `sysconf_set_disp`/`sysconf_disp_w/h/bpp` 实现 |
| `first/user/settings.c` | 修改 | case 1（显示器）+ case 4（用户）绘制与交互；新增 `g_disp_sel/g_pw_*` 静态状态；扩展 `settings_on_key/on_mouse` |
| `first/user/wm.c` | 修改 | `wm_session_reset` 新增三行复位 `g_ev_quit/g_ev_skip/g_ev_key_dirty` + 串口日志 |
| `first/boot/loader.asm` | 修改 | `vbe_setup` 末尾将候选列表写入 0x6500 + 计数写入 0x6600；新增 `load_disp_pref` 子程序并在激活前调用 |
| `first/kernel/core/user.c` | 修改 | `user_save` 改为"写记录区→回读校验→写超级块"三步（增强原子性） |

**不修改的文件**：`app.c`、`user.h`、`settings.h`（签名不变）、`wm.h`、`layout.h`（LBA 不变）。

---

## 2.7 验收映射

| spec 验收条件 | 设计落点 |
|--------------|---------|
| 5.1.1 规则 1 可用模式来源 | `gfx_mode_count/get` 数据源 = loader 候选列表 |
| 5.1.1 规则 2 当前模式标识 | `gfx_mode_current` 匹配 `g_w/g_h/g_bpp` |
| 5.1.1 规则 3 切换生效 | 持久化 + 提示重启生效（物理约束降级，见 2.1.3.1 决策 1） |
| 5.1.1 规则 4 持久化 | `sysconf_set_disp` + `sysconf_save` → LBA 6020 |
| 5.1.1 规则 5 取消保留 | Esc 不写 sysconf，分辨率不变 |
| 5.1.1 规则 6 禁止项 | 不直接改分辨率常量；切换后 `gfx_clear` 清残影 |
| 5.1.3 异常 1 硬件不支持 | `gfx_mode_count()==0` → 只读展示 |
| 5.1.3 异常 3 持久化失败 | `sysconf_save!=0` → 提示"重启后恢复默认" |
| 5.1.3 异常 4 列表为空 | 同异常 1 处理 |
| 5.2.1 规则 1 入口鉴权 | `PW_OLD → PW_NEW` 需 `user_verify==0` |
| 5.2.1 规则 2 两次一致 | `PW_CONFIRM → PW_DONE` 需 `new==confirm` |
| 5.2.1 规则 3 最小长度 | `len >= 1` 校验 |
| 5.2.1 规则 4 最大长度 | `len <= 14` 校验（与 `USER_PASS_SZ-1` 一致） |
| 5.2.1 规则 5 掩码显示 | 三个输入框均渲染 `stars[]='*'` |
| 5.2.1 规则 6 持久化生效 | `user_setpass + user_save` 后立即对 `user_verify` 生效 |
| 5.2.1 规则 7 失败不变 | 任一校验失败不调 `user_setpass` |
| 5.2.1 规则 8 禁止明文日志 | 日志仅记录操作结果 |
| 5.3.1 规则 1 标志复位 | `wm_session_reset` 复位 `g_ev_quit` |
| 5.3.1 规则 2 登录进桌面 | 修复后主循环首帧不 break |
| 5.3.1 规则 3 重复一致 | 每次进桌面均复位 |
| 5.3.1 规则 4 多入口一致 | 三入口均经 `wm_demo_run` → `wm_session_reset` |
| 5.3.1 规则 5 错误密码不变 | `app.c` 不改 |
| 5.3.1 规则 6 根因修复 | 复位标志，非延迟掩盖 |
| 4.2.2 原子持久化 | `user_save` 三步 + sysconf 单扇区 |
| 4.4.2 标志可追溯 | `wm_session_reset` 串口日志 |
| 4.2.5.4 用户数据兼容 | `UserRec` 不改，`sysconf_t` 字段偏移不变 |

---

**文档结束**。本设计覆盖 spec.md 全部 6 章需求，所有修改落点已精确到文件与函数，可在任务规划阶段直接分解为编码任务。

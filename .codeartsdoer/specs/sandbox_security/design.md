# 软件沙盒安全机制 实现方案设计文档

> 本文档将 `spec.md` 中定义的"软件沙盒安全机制"需求转化为可落地的技术架构与接口设计。
> 设计哲学：**对外极致安全**（统一沙盒测试确保无害后方可安装）+ **对内绝对自由**（用户拥有最高权限可批准绕过沙盒）。
> 技术栈：C（freestanding 裸机）/ snake_case 命名风格 / FSOS first/user 模块族。
> 文档版本：v1.0 ｜ 生成时间：2026-10-02

---

# 一、需求与存量功能关系分析

## 1.1 需求功能与存量功能对比

### 1.1.1 已实现功能

| 需求功能 | 存量功能 | 代码位置 | 匹配度 |
|---------|---------|---------|--------|
| 绕过批准权限校验（仅 PERM_ADMIN） | `permission_check(PERM_ADMIN)` 已提供管理员权限枚举与校验接口 | `first/platform/permission.h:5-11`、`permission.c:6-7` | 100% |
| 通知用户沙盒测试结果/绕过请求 | `platform_notify(message)` 已提供桌面通知通道 | `first/platform/platform.h:34`、`platform.c:13` | 75% |
| 沙盒隔离执行环境（被测软件隔离运行） | `vm_run(code,len)` 栈式字节码虚拟机，已具备隔离执行能力 | `first/user/vm.h:15`、`vm.c:80` | 50% |
| 用户二次确认对话框（绕过批准密码输入） | `gui_dialog_confirm(title,msg)`、`gui_dialog_form(...)` 已提供确认/表单对话框 | `first/user/gui.h:27,30`、`gui.c:65,151` | 75% |
| 设置中心集成点（沙盒策略配置 UI） | `settings_open/draw/on_key/on_mouse` 已提供 7 分类设置框架，含"系统"分类 | `first/user/settings.h:1-26`、`settings.c:13-18` | 50% |
| 沙盒工作目录（隔离文件系统根） | `path_get_temp()` 返回 `/tmp`，可用作沙盒工作根 | `first/platform/path.h:19`、`path.c:40` | 50% |
| 调试/日志输出通道（审计日志底层） | `serial_debug_putc(c)` 串口调试输出，全内核可用 | `first/kernel/drivers/serial.h:7` | 25% |
| 安装流程集成点（准入决策下游） | `installer_run`、`updater_install(pkg)`、`uninstaller_run` 已有安装/更新/卸载入口 | `first/user/installer.h:8`、`updater.h:33`、`uninstaller.h:6` | 75% |

**匹配度判定依据说明**：
- **100%**：接口签名与语义完全匹配需求，可直接调用无需改造。
- **75%**：接口可用但需补充参数/语义扩展（如 `platform_notify` 仅支持单条字符串，需扩展结构化报告；`gui_dialog_form` 需新增密码字段类型）。
- **50%**：基础设施可用但缺少关键能力（如 `vm_run` 无行为采集回调、无资源限制、无超时控制；`settings` 需新增"安全"分类与配置项）。
- **25%**：仅可作为底层通道，需在其上构建完整上层抽象（如 `serial_debug_putc` 仅字符输出，需构建结构化审计日志写入器）。

### 1.1.2 需要扩展的功能

| 需求功能 | 存量功能 | 差异说明 | 扩展方向 |
|---------|---------|---------|---------|
| 沙盒隔离执行 + 行为事件采集 | `vm_run(code,len)` | 现有 VM 仅执行字节码并输出到 VGA，**无行为事件回调、无资源限制、无超时、无重置** | 新增 `vm_run_sandbox(code,len,policy,event_cb)` 扩展接口；在 VM 解释循环中插入行为采集钩子；新增资源计数器与超时 watchdog；保持 `vm_run` 旧接口不变（向后兼容） |
| 沙盒策略配置 UI | `settings_draw/on_key/on_mouse` | 现有设置中心仅有 7 个分类，无"安全"分类，无策略编辑控件 | 在 `categories[]` 数组新增"安全"分类（index=7）；在 `settings_draw` switch 新增 case 渲染资源限制滑块、白/黑名单编辑器；不改动既有分类逻辑 |
| 通知系统结构化报告 | `platform_notify(message)` | 现有通知仅接受单条字符串，无法承载测试报告（结论+评级+行为清单） | 新增 `platform_notify_rich(title,body,severity)` 扩展接口；`platform_notify` 保持原语义；沙盒组件优先调用 rich 版本，降级时回退到 plain |
| 安装流程接入准入决策 | `updater_install(pkg)`、`installer_run` | 现有安装入口直接执行安装，**无前置准入检查钩子** | 在 `updater_install` / `installer_run` 入口处插入 `sandbox_admit(pkg)` 调用；根据准入决策结果决定是否继续；通过编译开关 `FSOS_SANDBOX_ENABLED` 控制启用，默认开启，关闭时降级为直接安装 |
| 用户二次确认密码输入 | `gui_dialog_form(fields)` | 现有表单字段无"密码"类型（hide 标志存在于 installer 内部 `ctl_t`，但 gui 对话框未暴露） | 在 `DialogField` 结构新增 `flags` 字段（bit0=密码隐藏）；`gui_dialog_form` 渲染时按 flags 切换 `*` 显示；不破坏既有调用方 |
| 审计日志底层通道 | `serial_debug_putc(c)` | 现有仅字符级串口输出，无结构化日志、无持久化、无检索 | 新增 `sandbox_audit` 模块封装结构化日志记录；底层先写串口+内存环形缓冲；持久化复用 `platform_save_file` 写入 `/var/sandbox_audit.log` |

### 1.1.3 需要新增的功能或接口

按业务模块分组，下列功能在存量代码中**完全没有对应实现**，需从零构建：

#### A. 沙盒准入决策核心（sandbox_core）
- **准入编排入口** `sandbox_admit(pkg)`：接收软件包，编排"信任检查→绕过检查→沙盒测试→危害判定→决策输出"全流程，返回准入决策。输入：软件包标识+来源+校验值；输出：准入决策（允许/拒绝/待确认）+测试报告。
- **降级模式** `sandbox_admit_degraded(pkg)`：当沙盒组件初始化失败时，安装流程调用的降级入口，直接放行并记录告警审计。

#### B. 沙盒测试执行器（sandbox_runner）
- **测试启动** `sandbox_test_run(pkg,policy,report_out)`：在隔离环境中运行被测软件，采集行为事件，生成测试报告。
- **行为事件采集**：在 VM 解释循环中钩取文件访问/网络请求/进程创建/系统调用事件，写入事件流。
- **资源限制执行**：CPU/内存/磁盘/网络四维配额计数与超限拦截。
- **超时 watchdog**：60 秒硬超时强制终止。
- **沙盒重置** `sandbox_reset()`：测试结束后清除沙盒内所有副作用。

#### C. 危害判定引擎（sandbox_judge）
- **规则集加载** `sandbox_rules_load(path)`：从规则文件加载危害规则集；失败时降级为内置最小规则集。
- **危害判定** `sandbox_judge(events,rules,verdict_out)`：对照规则集对行为事件流判定，输出"无害/可疑/有害"+风险评级。
- **风险评级聚合**：多行为触发不同评级时取最高（保守判定）。
- **白/黑名单应用**：白名单行为不触发告警，黑名单行为直接判有害。

#### D. 信任列表管理（sandbox_trust）
- **查询** `sandbox_trust_query(list_out)`：返回完整信任列表。
- **添加** `sandbox_trust_add(pkg_id,source,operator)`：管理员添加可信软件。
- **移除** `sandbox_trust_remove(pkg_id,operator)`：管理员移除可信软件。
- **匹配** `sandbox_trust_match(pkg_id)`：检查软件包是否在信任列表。
- **自动加入** `sandbox_trust_auto_add(pkg_id)`：测试通过后自动加入。
- **持久化**：信任列表写入 `/var/sandbox_trust.list`，启动时加载。

#### E. 沙盒策略配置（sandbox_policy）
- **加载** `sandbox_policy_load(policy_out)`：从 `/var/sandbox_policy.cfg` 加载策略；失败用默认策略。
- **保存** `sandbox_policy_save(policy,operator)`：校验合法性后持久化。
- **校验** `sandbox_policy_validate(policy,err_out)`：资源阈值非零非负、白黑名单互斥。
- **默认策略** `sandbox_policy_default()`：返回 spec 4.1.3 定义的默认配额。
- **快照与差异**：变更前后差异计算，供审计记录。

#### F. 审计日志（sandbox_audit）
- **写入** `sandbox_audit_write(event)`：结构化审计事件写入（先写后执行原则）。
- **检索** `sandbox_audit_query(filter,results_out)`：按时间/操作者/软件/决策类型多维检索。
- **持久化**：追加写入 `/var/sandbox_audit.log`，环形缓冲防丢失。
- **不可篡改**：仅追加模式，无修改/删除接口。

#### G. 绕过批准管理（sandbox_bypass）
- **发起** `sandbox_bypass_request(pkg,verdict)`：管理员发起绕过批准，触发密码二次确认。
- **执行** `sandbox_bypass_execute(pkg,operator,reason)`：密码校验通过后，先写审计再输出允许安装决策。
- **审计前置**：绕过批准必须审计写入成功后方可执行。

#### H. 沙盒统一初始化（sandbox_init）
- **初始化** `sandbox_init()`：系统启动时调用，加载信任列表、策略、规则集；任一失败不阻断系统启动，仅记录告警。
- **可用性查询** `sandbox_is_available()`：返回沙盒组件是否可用，安装流程据此决定是否走降级路径。

## 1.2 存量功能详细分析

### 1.2.1 权限系统（permission.h）

**接口契约**：
- `permission_request(type)` → `int`：请求权限，返回 1=授予/0=拒绝。副作用：可能触发用户授权 UI（当前裸机实现直接授予）。
- `permission_check(type)` → `int`：检查当前是否已拥有权限，无副作用。
- 权限枚举：`PERM_FILE_ACCESS=0, PERM_NETWORK, PERM_INSTALL, PERM_UNINSTALL, PERM_ADMIN`。

**业务规则**：
- 当前裸机实现（`permission.c:6-7`）对所有权限请求直接返回 1（授予），无实际权限隔离。
- `PERM_ADMIN` 是绕过批准权限的天然映射点，spec 4.5.2 明确要求"绕过批准权限映射至 PERM_ADMIN"。

**约束**：
- 接口签名稳定，不可改动枚举顺序（已安装代码依赖数值）。
- 裸机环境无用户态/内核态分隔，权限校验在调用点就地完成。
- **扩展点**：沙盒组件不修改 permission.h，仅消费 `PERM_ADMIN` 枚举进行绕过批准权限判定。

### 1.2.2 沙盒执行引擎（vm.h / vm.c）

**接口契约**：
- `vm_run(code,len)` → `int`：运行字节码，返回 `VM_OK=0`/`VM_HALT=1`/`VM_ERROR=-1`。
- `vm_command(args)`：终端 `vm <file>` 命令入口。
- 指令集：17 条指令（HALT/PUSH_I4/PUSH_STR/ADD/SUB/MUL/DIV/DUP/POP/PRINT_I/PRINT_S/PRINT_NL/JMP/JZ/JNZ/CMP_EQ/CMP_LT/CMP_GT）。

**业务规则**：
- 栈式字节码解释器，栈大小 256，最大字符串 256。
- 输出通过 `vm_putc` 写 VGA 文本（`vm.c:46-61`），无文件/网络/进程行为采集。
- **无资源限制**：无 CPU/内存/磁盘/网络配额计数。
- **无超时控制**：依赖字节码自然 HALT 或 JMP 循环。
- **无沙盒重置**：执行后栈与全局变量（`g_vm_col/g_vm_row`）残留。

**约束**：
- 裸机 freestanding，无 stdlib，无线程，单核执行。
- `vm_run` 已被终端 `vm` 命令消费，**不可修改其签名**。
- **扩展点**：新增 `vm_run_sandbox` 扩展接口（不改动 `vm_run`），在解释循环中通过函数指针注入行为采集钩子与资源计数回调。`vm.c` 内部解释循环需重构为可参数化的核心函数，`vm_run` 与 `vm_run_sandbox` 均委托至核心。

### 1.2.3 安装流程（installer / updater / uninstaller）

**接口契约**：
- `installer_run()`（weak 符号）：图形安装向导，写入硬盘后重启不返回。
- `updater_install(package_path)` → `int`：安装指定路径的软件包，0=成功。
- `updater_run(url,signature)` → `int`：完整 9 阶段更新流程（CHECK→DOWNLOAD→VERIFY→BACKUP→INSTALL→VERIFY_INSTALL→DONE/FAILED）。
- `uninstaller_run(complete)` → `int`：卸载，complete=1 清理全部。

**业务规则**：
- `installer_run` 是系统安装向导（写盘），非应用软件安装，**不在沙盒准入范围**（spec 4.5.5：系统组件不在沙盒测试范围）。
- `updater_install` 是应用软件安装的天然准入插入点。
- 当前 `updater.c` 实现为简化桩（`updater.c:34-37` 直接返回 0）。

**约束**：
- `installer_run` 声明为 `__attribute__((weak))`，链接期解析，不可改为强符号。
- 9 阶段状态机 `update_stage_t` 枚举稳定，不可改动。
- **扩展点**：在 `updater_install` 与 `updater_run` 的 `STAGE_INSTALL` 阶段入口插入 `sandbox_admit` 调用；通过编译宏 `FSOS_SANDBOX_ENABLED`（默认 1）控制，关闭时跳过准入直接安装（降级）。

### 1.2.4 设置中心（settings.h / settings.c）

**接口契约**：
- `settings_open/close/is_open/draw/on_key/on_mouse`：标准窗口生命周期接口。
- 内部分类数组 `categories[7]`：外观/显示器/声音/网络/用户/应用/系统。
- `g_category` 当前选中分类索引。

**业务规则**：
- macOS System Settings 风格：左 1/3 Sidebar + 右 2/3 Content。
- 当前仅"外观"分类（case 0）有实质内容，其余分类显示分类名占位。
- 事件处理：Esc 关闭，Up/Down 切换分类。

**约束**：
- 分类数组为静态硬编码，新增分类需同步修改 `N_CATEGORY` 宏与 `categories[]` 数组。
- 渲染依赖 `theme_get_color_idx`、`cjk_ui_text_over`、`gfx_fill_idx/fill_round_idx`，需复用同一渲染栈。
- **扩展点**：新增"安全"分类（index=7，`N_CATEGORY=8`），在 `settings_draw` switch 新增 `case 7` 渲染沙盒策略 UI；策略编辑控件复用 `gui_dialog_form` 表单。

### 1.2.5 通知与对话框（platform.h / gui.h）

**接口契约**：
- `platform_notify(message)`：桌面通知，无返回值，无确认语义。
- `gui_dialog_confirm(title,msg)` → `int`：模态确认对话框，返回 1=确认/0=取消。
- `gui_dialog_form(title,fields,nfields,ok,cancel)` → `int`：模态表单对话框，`DialogField` 结构含字段名、缓冲、最大长度。
- `gui_dialog_alert(title,msg)`：模态告警框（`legacy_compat.h:15`）。

**业务规则**：
- 对话框为模态阻塞调用，调用期间不返回事件循环。
- `DialogField` 当前无密码隐藏标志（installer 内部 `ctl_t.hide` 是独立实现）。

**约束**：
- 模态对话框在裸机单线程环境下阻塞，沙盒测试（最长 60 秒）期间不宜弹模态框，需在测试完成后才交互。
- **扩展点**：`DialogField` 新增 `flags` 字段（bit0=密码隐藏），向后兼容（既有调用方 flags=0 等价于明文）。

### 1.2.6 路径与持久化（path.h / platform.h）

**接口契约**：
- `path_get_home()` → `/`、`path_get_temp()` → `/tmp`、`path_join(dst,size,a,b)`、`path_normalize(path)`。
- `platform_save_file(path,data,len)` → `int`：保存文件，当前裸机实现返回 -1（未实现）。

**业务规则**：
- `path_get_temp` 返回的 `/tmp` 可作为沙盒工作根。
- `platform_save_file` 当前为桩（返回 -1），持久化信任列表/策略/审计需依赖 FSOS 文件系统（VFS）实际写入能力。

**约束**：
- `platform_save_file` 桩实现意味着持久化层需确认 VFS 写入可用性；若 VFS 不可写，审计与配置降级为内存模式并告警。
- **扩展点**：沙盒持久化路径约定 `/var/sandbox_trust.list`、`/var/sandbox_policy.cfg`、`/var/sandbox_audit.log`、`/var/sandbox_rules.rules`。

---
# 二、增量设计方案

## 2.1 实现模型

### 2.1.1 上下文视图

本组件在 FSOS 系统中的上下游交互关系如下：

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam shadowing false
skinparam rectangle {
    BackgroundColor #1E1E2E
    FontColor #CDD6F4
    BorderColor #89B4FA
}

rectangle "上游调用方" as Up {
    actor "普通用户" as U
    actor "管理员" as A
    rectangle "桌面环境\n(Launcher/FileMgr)" as Desktop
    rectangle "设置中心\n(settings)" as Settings
    rectangle "终端\n(shell)" as Shell
}

rectangle "软件沙盒安全机制\n(sandbox)" as Sandbox {
    rectangle "准入编排\n(sandbox_core)" as Core
    rectangle "测试执行\n(sandbox_runner)" as Runner
    rectangle "危害判定\n(sandbox_judge)" as Judge
    rectangle "信任列表\n(sandbox_trust)" as Trust
    rectangle "策略配置\n(sandbox_policy)" as Policy
    rectangle "审计日志\n(sandbox_audit)" as Audit
    rectangle "绕过批准\n(sandbox_bypass)" as Bypass
}

rectangle "下游依赖方" as Down {
    rectangle "权限系统\n(permission)" as Perm
    rectangle "沙盒执行引擎\n(vm)" as VM
    rectangle "通知系统\n(platform_notify)" as Notify
    rectangle "对话框\n(gui_dialog)" as Dialog
    rectangle "安装器\n(installer/updater)" as Installer
    rectangle "持久化\n(VFS /var/)" as VFS
    rectangle "审计日志文件\n(/var/sandbox_audit.log)" as AuditFile
}

U --> Desktop : 提交软件
A --> Settings : 配置策略/信任列表
A --> Shell : 绕过批准命令
Desktop --> Core : 软件安装请求
Settings --> Policy : 策略配置
Shell --> Bypass : 绕过批准

Core --> Trust : 查询/匹配
Core --> Bypass : 检查绕过
Core --> Runner : 启动测试
Core --> Judge : 危害判定
Core --> Audit : 决策审计
Runner --> VM : 隔离执行(扩展接口)
Runner --> Policy : 获取策略
Judge --> Policy : 白/黑名单
Bypass --> Perm : 校验PERM_ADMIN
Bypass --> Dialog : 密码二次确认
Bypass --> Audit : 绕过审计(先写)

Core --> Notify : 推送报告
Core --> Installer : 准入决策
Trust --> VFS : 持久化信任列表
Policy --> VFS : 持久化策略
Audit --> AuditFile : 追加写入

@enduml
```

**通信协议与调用频率**：
- 桌面环境 → sandbox_core：同步函数调用，每次软件安装请求 1 次。
- sandbox_core → vm：同步调用，每次沙盒测试 1 次，最长 60 秒。
- sandbox_* → sandbox_audit：同步调用，每次关键操作 1 次（先写后执行）。
- sandbox_* → VFS：同步文件 I/O，配置变更时写入，启动时加载。
- sandbox_core → platform_notify：同步调用，每次测试完成 1 次。

### 2.1.2 服务/组件总体架构

沙盒安全机制内部划分为 7 个松耦合模块，统一头文件 `first/user/sandbox.h` 聚合对外接口：

```plantuml
@startuml
skinparam componentStyle rectangle
skinparam shadowing false
skinparam rectangle {
    BackgroundColor #1E1E2E
    FontColor #CDD6F4
    BorderColor #89B4FA
}

package "first/user/sandbox.h (统一对外接口)" as API {
}

package "准入编排层" as L1 {
    rectangle "sandbox_core\n编排: 信任→绕过→测试→判定→决策" as Core
    rectangle "sandbox_bypass\n绕过批准: 权限→密码→审计→放行" as Bypass
}

package "测试与判定层" as L2 {
    rectangle "sandbox_runner\n隔离执行+行为采集+资源限制+超时" as Runner
    rectangle "sandbox_judge\n规则匹配+风险评级+白黑名单" as Judge
}

package "配置与审计层" as L3 {
    rectangle "sandbox_trust\n信任列表 CRUD + 持久化" as Trust
    rectangle "sandbox_policy\n策略 CRUD + 校验 + 持久化" as Policy
    rectangle "sandbox_audit\n结构化日志 + 检索 + 不可篡改" as Audit
}

API --> Core : sandbox_admit
API --> Bypass : sandbox_bypass_*
API --> Trust : sandbox_trust_*
API --> Policy : sandbox_policy_*
API --> Audit : sandbox_audit_*
API --> Runner : sandbox_test_run
API --> Judge : sandbox_judge

Core --> Trust
Core --> Bypass
Core --> Runner
Core --> Judge
Core --> Audit
Bypass --> Audit
Runner --> Policy
Judge --> Policy

@enduml
```

**模块职责与依赖关系**：
- **sandbox_core**（编排层）：唯一对安装流程暴露的入口，编排全流程决策；依赖 trust/bypass/runner/judge/audit；不直接依赖 policy（通过 runner/judge 间接消费）。
- **sandbox_bypass**（绕过批准）：独立模块，处理权限校验+密码二次确认+审计前置+放行；依赖 audit/permission/gui_dialog。
- **sandbox_runner**（测试执行）：封装 vm 扩展接口，注入行为采集与资源限制；依赖 policy（获取配额）/vm。
- **sandbox_judge**（危害判定）：纯逻辑模块，输入事件流+规则集，输出结论+评级；依赖 policy（白黑名单）。
- **sandbox_trust**（信任列表）：CRUD + 持久化；依赖 audit（变更审计）/VFS。
- **sandbox_policy**（策略配置）：CRUD + 校验 + 持久化；依赖 audit（变更审计）/VFS。
- **sandbox_audit**（审计日志）：底层模块，被所有模块依赖；依赖 VFS/serial_debug。

**配置项及取值策略**：
- `FSOS_SANDBOX_ENABLED`（编译宏，默认 1）：控制安装流程是否接入准入决策；0 时降级为直接安装并告警。
- `SANDBOX_TEST_TIMEOUT_SEC`（编译常量，默认 60）：沙盒测试硬超时。
- `SANDBOX_AUDIT_RING_SIZE`（编译常量，默认 256）：审计内存环形缓冲条目数。
- `SANDBOX_MAX_EVENTS`（编译常量，默认 1024）：单次测试最大行为事件采集数。
- `SANDBOX_TRUST_MAX`（编译常量，默认 128）：信任列表最大条目数。

### 2.1.3 实现设计文档

#### 2.1.3.1 准入决策状态机

`sandbox_admit` 编排全流程的状态流转：

```plantuml
@startuml
skinparam shadowing false
title 沙盒准入决策状态机

[*] --> CheckAvailable : sandbox_admit(pkg)

CheckAvailable --> Degraded : 沙盒不可用
CheckAvailable --> CheckTrust : 沙盒可用

CheckTrust --> AdmitAllow : 在信任列表\n(依据:信任列表免测)
CheckTrust --> CheckBypass : 不在信任列表

CheckBypass --> AdmitAllow : 已有绕过批准\n(依据:管理员绕过批准)
CheckBypass --> RunTest : 无绕过批准

RunTest --> TestFailed : 引擎崩溃/不可用
RunTest --> TestTimeout : 超60秒
RunTest --> TestIncomplete : 事件采集丢失
RunTest --> Judge : 测试正常完成

Judge --> AdmitAllow : 结论=无害\n(自动加入信任列表)
Judge --> AdmitDeny : 结论=有害
Judge --> AdmitConfirm : 结论=可疑

TestFailed --> AdmitConfirm : 待用户确认\n(依据:测试失败降级)
TestTimeout --> AdmitConfirm : 待用户确认
TestIncomplete --> AdmitConfirm : 待用户确认

AdmitDeny --> [*] : 输出拒绝安装
AdmitAllow --> [*] : 输出允许安装
AdmitConfirm --> [*] : 输出待用户确认\n(展示报告, 等待用户/管理员决策)

Degraded --> [*] : 输出允许安装+告警审计\n(依据:测试失败降级)

@enduml
```

**状态触发条件与处理策略**：
- **CheckAvailable**：调用 `sandbox_is_available()`，false 时进入 Degraded（spec 4.5.6 降级策略）。
- **CheckTrust**：调用 `sandbox_trust_match(pkg_id)`，命中则直接允许（spec 5.4 规则 4）。
- **CheckBypass**：检查本次请求是否携带管理员绕过批准令牌（绕过批准在请求前已完成）。
- **RunTest**：调用 `sandbox_test_run`，最长 60 秒，超时由 watchdog 强制终止。
- **Judge**：调用 `sandbox_judge`，对照规则集判定。
- **AdmitAllow（无害）**：自动调用 `sandbox_trust_auto_add`（spec 5.4 规则 4）。
- **AdmitDeny（有害）**：不自动安装，仅当后续管理员行使绕过批准方可安装（spec 5.2 规则 3）。
- **Degraded**：沙盒不可用时，记录告警审计后允许安装（spec 4.5.6，不阻断用户安装能力）。

#### 2.1.3.2 绕过批准流程

```plantuml
@startuml
skinparam shadowing false
title 绕过批准活动图

start
:管理员发起绕过批准\nsandbox_bypass_request(pkg,verdict);
:调用 permission_check(PERM_ADMIN);
if (权限校验通过?) then (是)
    :弹出 gui_dialog_form\n(密码字段 + 理由字段);
    :管理员输入密码+理由;
    if (密码二次确认正确?) then (是)
        :构造审计事件\n(操作者,软件,时间,理由,测试结论);
        :调用 sandbox_audit_write;
        if (审计写入成功?) then (是)
            :输出允许安装决策(绕过);
            stop
        else (否)
            :拒绝绕过, 阻断安装\n提示审计系统异常;
            stop
        endif
    else (否)
        :记录失败审计日志;
        :提示密码错误, 拒绝绕过;
        stop
    endif
else (否)
    :提示权限不足;
    stop
endif

@enduml
```

**关键决策点**：
- **审计前置原则**（spec 5.6 规则 2）：必须 `sandbox_audit_write` 返回成功后才输出允许安装决策；审计写入失败则拒绝绕过并阻断安装（spec 5.3.3 异常 2）。
- **密码二次确认**（spec 4.3.3）：复用 `gui_dialog_form` 扩展的密码字段（flags bit0=1）。
- **理由可空**（spec 5.3 规则 5）：理由字段允许留空，但仍记录至审计。

#### 2.1.3.3 沙盒测试执行流程

```plantuml
@startuml
skinparam shadowing false
title 沙盒测试执行活动图

start
:sandbox_test_run(pkg, policy, report_out);
:初始化沙盒工作目录\n(path_get_temp + /sandbox_<pid>);
:配置资源配额\n(CPU/内存/磁盘/网络);
:启动 60 秒超时 watchdog;
:调用 vm_run_sandbox(code, len, policy, event_cb);

while (VM 执行中?) is (是)
    :VM 解释循环每条指令;
    :钩取行为事件\n(文件/网络/进程/系统调用);
    :写入事件流(上限 SANDBOX_MAX_EVENTS);
    :累加资源计数;
    if (资源超限?) then (是)
        :限制资源至阈值内;
        :记录超限行为事件;
    else (否)
    endif
    if (watchdog 超时?) then (是)
        :强制终止 VM;
    else (否)
    endif
endwhile (否)

:采集 VM 退出码;
:重置沙盒环境(清除副作用);
:组装测试报告\n(结论占位+事件清单+耗时+时间戳);
:返回报告(由 core 调用 judge 填充结论);

stop

@enduml
```

**事务设计**：
- 沙盒测试为**单事务原子操作**：要么完整完成并重置，要么异常终止并回收资源。
- 沙盒工作目录在测试结束后**必须删除**（spec 5.1 规则 6 禁止项），无论测试成功或失败。
- 资源计数器在测试启动时归零，测试结束时随沙盒重置一并销毁。

#### 2.1.3.4 扩展点设计

- **危害规则集增量更新**（spec 4.4.3）：`sandbox_rules_load` 支持热加载，加载时复制一份新规则集到内存，原子替换指针；正在进行的测试沿用旧规则集指针至完成。
- **策略待生效机制**（spec 5.5 规则 7）：策略变更时若有测试进行中，新策略标记为 `pending`，当前测试完成后原子切换为 `active`。
- **审计降级**（spec 5.6.3 异常 1）：审计写入失败时，关键操作（绕过批准）阻断，非关键操作（普通查询）降级为内存环形缓冲并告警。

---
## 2.2 接口设计

### 2.2.1 总体设计

**接口分类依据**：按调用方角色与调用时机分为四类：
1. **安装流程接入接口**：被 installer/updater 调用，同步阻塞，返回准入决策。
2. **管理员管理接口**：被设置中心/终端调用，执行信任列表/策略/绕过操作。
3. **查询接口**：被任意已认证用户调用，只读，无副作用。
4. **系统初始化接口**：被系统启动流程调用，一次性。

**接口继承体系**：无继承（C 语言），通过 `sandbox.h` 统一头文件聚合所有对外接口。

**接口变更策略**：
- 所有接口采用 snake_case 命名，前缀 `sandbox_` 模块名_动词。
- 接口一经定义签名不可变（向后兼容）；新增能力通过新增接口而非修改既有接口。
- 结构体字段仅追加（尾部追加新字段），不删除不重排，保证 ABI 兼容。

**接口清单总览**：

| 接口分类 | 接口名 | 稳定性 | 调用方 |
|---------|--------|--------|--------|
| 系统初始化 | `sandbox_init` | 稳定 | 系统启动 |
| 系统初始化 | `sandbox_is_available` | 稳定 | installer/updater |
| 安装接入 | `sandbox_admit` | 稳定 | installer/updater |
| 安装接入 | `sandbox_admit_degraded` | 稳定 | installer/updater（降级路径） |
| 测试执行 | `sandbox_test_run` | 稳定 | sandbox_core 内部 |
| 危害判定 | `sandbox_judge` | 稳定 | sandbox_core 内部 |
| 绕过批准 | `sandbox_bypass_request` | 稳定 | 终端/桌面 |
| 信任列表 | `sandbox_trust_query/match/add/remove/auto_add` | 稳定 | 设置中心/终端/core |
| 策略配置 | `sandbox_policy_load/save/validate/default` | 稳定 | 设置中心 |
| 审计日志 | `sandbox_audit_write/query` | 稳定 | 所有 sandbox_* 模块/管理员检索 |
| VM 扩展 | `vm_run_sandbox` | 稳定 | sandbox_runner |

### 2.2.2 接口清单

#### 2.2.2.1 系统初始化接口

```c
// 系统启动时调用, 加载信任列表/策略/规则集; 任一失败不阻断启动, 仅告警审计
// 返回: 1=全部加载成功, 0=部分失败(已降级, 仍可用)
int sandbox_init(void);

// 查询沙盒组件是否可用(安装流程据此决定是否走降级路径)
// 返回: 1=可用, 0=不可用(应走 sandbox_admit_degraded)
int sandbox_is_available(void);
```

- **业务说明**：`sandbox_init` 在系统启动早期调用，加载四类持久化数据；`sandbox_is_available` 供安装流程在每次准入前快速判断。
- **前置条件**：`sandbox_init` 仅调用一次；VFS 已挂载（`/var` 可写）。
- **后置条件**：成功时信任列表/策略/规则集驻内存；失败时加载默认值并告警审计。
- **异常映射**：加载失败 → 返回 0 + 告警审计 + 使用默认策略/空信任列表/内置最小规则集。
- **调用示例**：
  ```c
  // 系统启动序列
  if (!sandbox_init()) {
      platform_notify("沙盒安全机制初始化部分失败, 已降级");
  }
  ```

#### 2.2.2.2 准入决策接口

```c
// 软件包标识(用于信任匹配与审计追溯)
typedef struct {
    char id[64];          // 软件包唯一标识(哈希或名称+版本)
    char source[32];      // 来源: "network"/"external"/"third_party"
    char checksum[65];    // SHA-256 十六进制(64字符+结束符)
    char path[256];       // 软件包在本地文件系统的路径
} sandbox_package_t;

// 准入决策结果
typedef enum {
    SANDBOX_ADMIT_ALLOW = 0,    // 允许安装
    SANDBOX_ADMIT_DENY,         // 拒绝安装
    SANDBOX_ADMIT_CONFIRM,      // 待用户确认
} sandbox_admit_result_t;

// 决策依据
typedef enum {
    SANDBOX_REASON_TEST_PASS = 0,       // 沙盒测试通过
    SANDBOX_REASON_TEST_HARMFUL,        // 沙盒测试有害
    SANDBOX_REASON_TEST_SUSPICIOUS,     // 沙盒测试可疑
    SANDBOX_REASON_TRUSTED,             // 信任列表免测
    SANDBOX_REASON_BYPASS,              // 管理员绕过批准
    SANDBOX_REASON_DEGRADED,            // 测试失败降级
} sandbox_admit_reason_t;

// 准入决策输出
typedef struct {
    sandbox_admit_result_t result;
    sandbox_admit_reason_t reason;
    uint32_t timestamp;                // 决策时间戳(系统滴答)
    // 测试报告(仅当经过沙盒测试时填充, 否则零值)
    char test_verdict[16];             // "harmless"/"suspicious"/"harmful"/"timeout"/"failed"/"incomplete"
    char risk_level[8];                // "low"/"medium"/"high"/"critical"(仅可疑/有害时)
    uint32_t test_duration_sec;        // 测试耗时(秒)
} sandbox_admit_decision_t;

// 准入编排主入口: 安装流程调用, 同步阻塞(最长65秒), 返回准入决策
// 入参 pkg: 软件包标识; 出参 decision: 决策结果
// 返回: 1=决策已生成(调用方按 decision.result 执行), 0=决策失败(应走降级)
int sandbox_admit(const sandbox_package_t* pkg, sandbox_admit_decision_t* decision);

// 降级准入: 沙盒不可用时安装流程调用, 直接放行并记录告警审计
// 返回: 1=已放行(含告警审计), 0=审计写入失败(安装流程应提示用户)
int sandbox_admit_degraded(const sandbox_package_t* pkg);
```

- **业务说明**：`sandbox_admit` 是安装流程接入沙盒的唯一入口，编排全流程决策；`sandbox_admit_degraded` 是降级路径，spec 4.5.6 要求"不阻断用户安装能力"。
- **前置条件**：`pkg` 非空且 `id`/`source`/`checksum`/`path` 已填充；`decision` 非空。
- **后置条件**：`decision` 填充完整；审计日志已记录准入决策事件；若结论为无害则软件已自动加入信任列表。
- **异常映射**：沙盒不可用 → 返回 0（调用方应改调 `sandbox_admit_degraded`）；审计失败 → 返回 0。
- **调用示例**：
  ```c
  sandbox_package_t pkg = {.id="app_x_v1.2", .source="network", .checksum="abc...", .path="/tmp/app_x.pkg"};
  sandbox_admit_decision_t decision;
  if (sandbox_is_available()) {
      if (sandbox_admit(&pkg, &decision)) {
          if (decision.result == SANDBOX_ADMIT_ALLOW) {
              updater_install(pkg.path);
          } else if (decision.result == SANDBOX_ADMIT_DENY) {
              platform_notify("软件被拒绝安装: 沙盒测试有害");
          } else {
              // 待用户确认: 展示报告, 等待用户决策
          }
      } else {
          sandbox_admit_degraded(&pkg);
      }
  } else {
      sandbox_admit_degraded(&pkg);
  }
  ```

#### 2.2.2.3 沙盒测试执行接口

```c
// 行为事件类型
typedef enum {
    SANDBOX_EVENT_FILE_ACCESS = 0,   // 文件访问
    SANDBOX_EVENT_NETWORK,           // 网络请求
    SANDBOX_EVENT_PROCESS_CREATE,    // 进程创建
    SANDBOX_EVENT_SYSCALL,           // 系统调用
    SANDBOX_EVENT_RESOURCE_EXCEED,   // 资源超限
    SANDBOX_EVENT_BOUNDARY_VIOLATION,// 越界访问
} sandbox_event_type_t;

// 行为事件记录
typedef struct {
    sandbox_event_type_t type;
    uint32_t timestamp;              // 事件时间戳
    char detail[128];                // 事件详情(路径/URL/命令等)
    uint32_t resource_value;         // 资源用量(仅 RESOURCE_EXCEED)
} sandbox_event_t;

// 测试结论
typedef enum {
    SANDBOX_VERDICT_HARMLESS = 0,
    SANDBOX_VERDICT_SUSPICIOUS,
    SANDBOX_VERDICT_HARMFUL,
    SANDBOX_VERDICT_TIMEOUT,
    SANDBOX_VERDICT_FAILED,
    SANDBOX_VERDICT_INCOMPLETE,
} sandbox_verdict_t;

// 沙盒测试报告
typedef struct {
    sandbox_verdict_t verdict;
    char risk_level[8];              // 风险评级
    sandbox_event_t events[1024];    // 行为事件清单(上限 SANDBOX_MAX_EVENTS)
    int event_count;                 // 实际事件数
    uint32_t duration_sec;           // 测试耗时
    uint32_t timestamp;              // 完成时间戳
    int complete;                    // 1=完整, 0=事件采集丢失
} sandbox_test_report_t;

// 沙盒策略(资源限制+白黑名单)
typedef struct {
    uint32_t cpu_limit_percent;      // CPU 限制(1-100, 默认25)
    uint32_t memory_limit_mb;        // 内存限制(1-1024, 默认128)
    uint32_t disk_write_limit_mb;    // 磁盘写入限制(1-1024, 默认50)
    uint32_t network_limit_kbps;     // 网络带宽限制(1-10240, 默认1024)
    char whitelist[16][64];          // 行为白名单(最多16项, 每项64字符)
    int whitelist_count;
    char blacklist[16][64];          // 行为黑名单
    int blacklist_count;
} sandbox_policy_t;

// 沙盒测试执行: 在隔离环境中运行被测软件, 采集行为, 生成报告
// 入参 pkg/policy; 出参 report_out
// 返回: 1=测试完成(查看 report_out.verdict), 0=测试启动失败(引擎不可用)
int sandbox_test_run(const sandbox_package_t* pkg,
                     const sandbox_policy_t* policy,
                     sandbox_test_report_t* report_out);
```

- **业务说明**：封装 vm 扩展接口，注入行为采集与资源限制；测试结束后自动重置沙盒。
- **前置条件**：`pkg`/`policy`/`report_out` 非空；vm 引擎可用。
- **后置条件**：`report_out` 填充完整；沙盒工作目录已清除；VM 状态已重置。
- **异常映射**：VM 崩溃 → `verdict=FAILED` + 返回 1；超时 → `verdict=TIMEOUT` + 返回 1；事件丢失 → `complete=0` + `verdict=INCOMPLETE`；启动失败 → 返回 0。
- **调用示例**：由 `sandbox_core` 内部调用，不直接对外。

#### 2.2.2.4 危害判定接口

```c
// 危害规则(单条)
typedef struct {
    sandbox_event_type_t trigger_event;  // 触发事件类型
    char pattern[64];                     // 事件详情匹配模式(前缀匹配)
    char risk_level[8];                   // 命中后赋予的风险评级
    int is_harmful;                       // 1=直接判定有害, 0=可疑
} sandbox_rule_t;

// 危害规则集
typedef struct {
    sandbox_rule_t rules[64];             // 规则数组(最多64条)
    int rule_count;
} sandbox_ruleset_t;

// 危害判定: 对照规则集对行为事件流判定
// 入参 events/event_count/rules/policy(白黑名单); 出参 verdict_out/risk_out
// 返回: 1=判定完成, 0=规则集为空(使用内置最小规则集降级判定)
int sandbox_judge(const sandbox_event_t* events, int event_count,
                  const sandbox_ruleset_t* rules,
                  const sandbox_policy_t* policy,
                  sandbox_verdict_t* verdict_out, char* risk_out);
```

- **业务说明**：纯逻辑判定，无副作用；黑名单行为直接判有害，白名单行为不触发告警，其余按规则集匹配。
- **前置条件**：`events`/`verdict_out`/`risk_out` 非空；`rules` 可为空（降级用内置最小规则集）。
- **后置条件**：`verdict_out`/`risk_out` 填充；多行为触发不同评级时取最高（保守判定）。
- **异常映射**：规则集为空 → 返回 0 + 使用内置最小规则集（spec 5.2.3 异常 1）。
- **调用示例**：由 `sandbox_core` 内部调用。

#### 2.2.2.5 绕过批准接口

```c
// 管理员发起绕过批准: 触发权限校验+密码二次确认+审计前置+放行
// 入参 pkg/verdict(当前测试结论, 纳审计用); 出参 reason_out(采集到的理由, 供调用方记录)
// 返回: 1=绕过批准成功(允许安装), 0=绕过失败(权限不足/密码错误/审计失败)
int sandbox_bypass_request(const sandbox_package_t* pkg,
                           sandbox_verdict_t verdict,
                           char* reason_out, int reason_size);
```

- **业务说明**：编排权限校验→密码二次确认→审计写入→放行；体现"对内绝对自由"。
- **前置条件**：`pkg` 非空；当前用户已认证。
- **后置条件**：成功时审计日志已记录绕过事件（含操作者/软件/时间/理由/测试结论）；失败时记录失败审计。
- **异常映射**：权限不足 → 返回 0 + 提示权限不足；密码错误 → 返回 0 + 失败审计；审计失败 → 返回 0 + 阻断安装（spec 5.3.3 异常 2）。
- **调用示例**：
  ```c
  char reason[128];
  if (sandbox_bypass_request(&pkg, SANDBOX_VERDICT_HARMFUL, reason, sizeof(reason))) {
      updater_install(pkg.path);  // 绕过批准成功, 执行安装
  }
  ```

#### 2.2.2.6 信任列表管理接口

```c
// 信任来源
typedef enum {
    SANDBOX_TRUST_SYSTEM = 0,       // 系统预置
    SANDBOX_TRUST_USER_ADD,         // 用户手动添加
    SANDBOX_TRUST_AUTO,             // 沙盒测试通过自动加入
} sandbox_trust_source_t;

// 信任列表项
typedef struct {
    char package_id[64];
    sandbox_trust_source_t source;
    uint32_t add_timestamp;
    char operator[32];              // 添加操作者用户名
} sandbox_trust_entry_t;

// 查询完整信任列表(出参 list_out 数组, 返回条目数)
int sandbox_trust_query(sandbox_trust_entry_t* list_out, int max_count);

// 匹配: 检查软件包是否在信任列表(返回 1=在, 0=不在)
int sandbox_trust_match(const char* package_id);

// 添加(仅管理员): 返回 1=成功, 0=权限不足/存储失败/已存在(幂等)
int sandbox_trust_add(const char* package_id, sandbox_trust_source_t source,
                      const char* operator_name);

// 移除(仅管理员): 返回 1=成功, 0=权限不足/不存在
int sandbox_trust_remove(const char* package_id, const char* operator_name);

// 自动加入(测试通过后由 core 调用): 返回 1=成功, 0=失败
int sandbox_trust_auto_add(const char* package_id);
```

- **业务说明**：信任列表 CRUD + 持久化；查询响应 ≤100ms（spec 4.1.2，内存匹配）。
- **前置条件**：add/remove 需 `permission_check(PERM_ADMIN)==1`；`package_id` 非空。
- **后置条件**：变更后持久化至 `/var/sandbox_trust.list`；审计日志已记录变更。
- **异常映射**：权限不足 → 返回 0；存储失败 → 回滚 + 告警（spec 5.4.3 异常 1）；重复添加 → 幂等返回 0 + 提示已存在（spec 5.4.3 异常 2）。

#### 2.2.2.7 策略配置接口

```c
// 加载当前策略(从持久化或默认)
int sandbox_policy_load(sandbox_policy_t* policy_out);

// 保存策略(仅管理员, 含合法性校验+审计)
// 返回: 1=成功, 0=权限不足/校验失败/存储失败
int sandbox_policy_save(const sandbox_policy_t* policy, const char* operator_name);

// 校验策略合法性(返回 1=合法, 0=非法; err_out 填充非法原因)
int sandbox_policy_validate(const sandbox_policy_t* policy, char* err_out, int err_size);

// 默认策略(spec 4.1.3 定义的默认配额)
void sandbox_policy_default(sandbox_policy_t* policy_out);
```

- **业务说明**：策略 CRUD + 校验 + 持久化；变更前后差异纳入审计（spec 5.5 规则 5）。
- **前置条件**：save 需管理员权限；`policy` 非空。
- **后置条件**：save 成功后持久化至 `/var/sandbox_policy.cfg`；审计记录含前后差异；正在进行的测试沿用旧策略至完成（spec 5.5 规则 7）。
- **异常映射**：校验失败 → 返回 0 + `err_out` 填充原因（spec 5.5.3 异常 1）；存储失败 → 回滚至旧策略 + 告警（spec 5.5.3 异常 2）。

#### 2.2.2.8 审计日志接口

```c
// 审计事件类型
typedef enum {
    SANDBOX_AUDIT_TEST = 0,         // 沙盒测试
    SANDBOX_AUDIT_ADMIT,            // 准入决策
    SANDBOX_AUDIT_BYPASS,           // 绕过批准
    SANDBOX_AUDIT_TRUST_CHANGE,     // 信任列表变更
    SANDBOX_AUDIT_POLICY_CHANGE,    // 策略变更
} sandbox_audit_type_t;

// 审计事件
typedef struct {
    sandbox_audit_type_t type;
    char operator[32];              // 操作者
    char target_software[64];       // 目标软件(可为空)
    uint32_t timestamp;
    char decision_result[16];       // 决策结果(可为空)
    char test_verdict[16];          // 测试结论(可为空)
    char bypass_reason[128];        // 绕过理由(可为空)
    char change_diff[256];          // 变更前后差异(可为空)
} sandbox_audit_event_t;

// 审计检索过滤器
typedef struct {
    uint32_t time_start;            // 时间范围起(0=不限)
    uint32_t time_end;              // 时间范围止(0=不限)
    char operator_filter[32];       // 操作者(空=不限)
    char software_filter[64];       // 目标软件(空=不限)
    sandbox_audit_type_t type_filter;  // 事件类型(-1=不限)
} sandbox_audit_filter_t;

// 写入审计事件(先写后执行原则: 关键操作必须此调用成功后方可执行后续)
// 返回: 1=写入成功, 0=写入失败(关键操作应阻断)
int sandbox_audit_write(const sandbox_audit_event_t* event);

// 检索审计日志(出参 results_out 数组, 返回匹配条目数, -1=检索超时)
int sandbox_audit_query(const sandbox_audit_filter_t* filter,
                        sandbox_audit_event_t* results_out, int max_count);
```

- **业务说明**：结构化审计日志，先写后执行原则（spec 5.6 规则 2）；不可篡改（仅追加，无修改/删除接口，spec 5.6 规则 5）。
- **前置条件**：`event` 各字段按事件类型填充（非该类型字段留空）。
- **后置条件**：事件已追加至 `/var/sandbox_audit.log` + 内存环形缓冲。
- **异常映射**：写入失败 → 返回 0（关键操作阻断，非关键操作降级为内存缓冲 + 告警，spec 5.6.3 异常 1）；检索超时 → 返回 -1 + 提示缩小范围（spec 5.6.3 异常 2）。

#### 2.2.2.9 VM 扩展接口

```c
// VM 沙盒执行扩展(不改动原 vm_run, 新增此接口供 sandbox_runner 调用)
// 入参 code/len: 字节码; policy: 资源限制; event_cb: 行为采集回调
// event_cb(type, detail, resource_value) 由 VM 解释循环在关键指令处调用
// 返回: VM_OK/VM_HALT/VM_ERROR(同原语义)
int vm_run_sandbox(const uint8_t* code, int len,
                   const sandbox_policy_t* policy,
                   void (*event_cb)(sandbox_event_type_t type,
                                    const char* detail,
                                    uint32_t resource_value));
```

- **业务说明**：在 `vm_run` 基础上扩展行为采集与资源限制；`vm.c` 内部解释循环重构为可参数化核心，`vm_run` 与 `vm_run_sandbox` 均委托至核心。
- **前置条件**：`code` 非空；`policy` 非空；`event_cb` 可为空（空时等价于 `vm_run`）。
- **后置条件**：VM 状态已重置；行为事件已通过 `event_cb` 回调。
- **异常映射**：资源超限 → 限制至阈值内 + 通过 `event_cb` 上报 `RESOURCE_EXCEED`；越界访问 → 拦截 + 通过 `event_cb` 上报 `BOUNDARY_VIOLATION`。
- **向后兼容**：`event_cb=NULL` 且 `policy=NULL` 时语义等价于 `vm_run`。

---
## 2.3 数据模型

### 2.3.1 设计目标

数据模型需支持的业务场景：
1. 软件包准入全流程（提交→测试→判定→决策→安装/绕过）的状态流转与审计追溯。
2. 信任列表的快速匹配（≤100ms，内存常驻）。
3. 策略配置的合法性校验与持久化。
4. 审计日志的追加写入与多维检索。
5. 行为事件流的高频采集（单次测试最多 1024 事件）。

性能、容量、扩展性目标：
- 信任列表内存常驻，最大 128 条（`SANDBOX_TRUST_MAX`），匹配为 O(n) 线性扫描（128 条 < 100ms）。
- 审计日志内存环形缓冲 256 条（`SANDBOX_AUDIT_RING_SIZE`）+ 文件追加持久化。
- 行为事件单次测试上限 1024（`SANDBOX_MAX_EVENTS`），超出标记 `complete=0`。
- 策略与规则集内存常驻，单例。

与存量数据的兼容策略：
- 全部新增数据结构，不改动既有结构体（`permission_type_t`/`update_stage_t`/`DialogField` 等保持不变）。
- `DialogField` 仅尾部追加 `flags` 字段（ABI 兼容）。
- 持久化文件全部新增于 `/var/`，不触碰既有文件。

### 2.3.2 模型实现

核心领域对象的类图与关系：

```plantuml
@startuml
skinparam classAttributeIconSize 0
skinparam shadowing false

class sandbox_package_t {
    +id : char[64]
    +source : char[32]
    +checksum : char[65]
    +path : char[256]
}

class sandbox_policy_t {
    +cpu_limit_percent : uint32
    +memory_limit_mb : uint32
    +disk_write_limit_mb : uint32
    +network_limit_kbps : uint32
    +whitelist : char[16][64]
    +whitelist_count : int
    +blacklist : char[16][64]
    +blacklist_count : int
    +validate() : int
}

class sandbox_event_t {
    +type : sandbox_event_type_t
    +timestamp : uint32
    +detail : char[128]
    +resource_value : uint32
}

class sandbox_test_report_t {
    +verdict : sandbox_verdict_t
    +risk_level : char[8]
    +events : sandbox_event_t[1024]
    +event_count : int
    +duration_sec : uint32
    +timestamp : uint32
    +complete : int
}

class sandbox_rule_t {
    +trigger_event : sandbox_event_type_t
    +pattern : char[64]
    +risk_level : char[8]
    +is_harmful : int
}

class sandbox_ruleset_t {
    +rules : sandbox_rule_t[64]
    +rule_count : int
}

class sandbox_trust_entry_t {
    +package_id : char[64]
    +source : sandbox_trust_source_t
    +add_timestamp : uint32
    +operator : char[32]
}

class sandbox_audit_event_t {
    +type : sandbox_audit_type_t
    +operator : char[32]
    +target_software : char[64]
    +timestamp : uint32
    +decision_result : char[16]
    +test_verdict : char[16]
    +bypass_reason : char[128]
    +change_diff : char[256]
}

class sandbox_admit_decision_t {
    +result : sandbox_admit_result_t
    +reason : sandbox_admit_reason_t
    +timestamp : uint32
    +test_verdict : char[16]
    +risk_level : char[8]
    +test_duration_sec : uint32
}

sandbox_test_report_t *-- sandbox_event_t : contains 1..1024
sandbox_ruleset_t *-- sandbox_rule_t : contains 1..64

@enduml
```

**对象创建与销毁策略**：
- `sandbox_package_t`/`sandbox_admit_decision_t`：栈上分配，由调用方填充，准入完成后销毁。
- `sandbox_policy_t`/`sandbox_ruleset_t`：全局单例（`static`），`sandbox_init` 时加载，常驻至系统关闭。
- `sandbox_trust_entry_t[]`：全局数组（`static sandbox_trust_entry_t g_trust_list[SANDBOX_TRUST_MAX]`），常驻内存。
- `sandbox_test_report_t`：栈上分配，由 `sandbox_test_run` 填充，判定完成后由 core 消费。
- `sandbox_audit_event_t`：栈上临时构造，`sandbox_audit_write` 内部复制至环形缓冲 + 持久化文件后销毁。
- `sandbox_event_t[]`：作为 `sandbox_test_report_t` 内嵌数组，随报告一同分配。

**持久化策略**（不包含表结构，仅文件格式约定）：
- `/var/sandbox_trust.list`：文本行格式 `package_id|source|timestamp|operator`，启动时逐行解析加载至内存数组。
- `/var/sandbox_policy.cfg`：文本键值对格式 `cpu=25\nmemory=128\ndisk=50\nnetwork=1024\nwhitelist=...\nblacklist=...`。
- `/var/sandbox_audit.log`：追加写入，文本行格式 `timestamp|type|operator|software|result|verdict|reason|diff`。
- `/var/sandbox_rules.rules`：规则集文本格式 `trigger_event|pattern|risk_level|is_harmful`，由系统维护者签发。
- 持久化通过 `platform_save_file` 写入；若 VFS 不可写（`platform_save_file` 返回 -1），降级为内存模式并告警审计。

---

## 2.4 与现有系统的集成点

### 2.4.1 安装流程集成（installer / updater / uninstaller）

**集成方式**：在 `updater_install` 与 `updater_run` 的 `STAGE_INSTALL` 阶段入口插入准入决策。

**改造范围**：
- `first/user/updater.c`：在 `updater_install` 函数入口处增加准入检查（受 `FSOS_SANDBOX_ENABLED` 宏控制）。
- `first/user/installer.c`：**不改动**（系统安装向导，spec 4.5.5 不在沙盒范围）。
- `first/user/uninstaller.c`：**不改动**（卸载不涉及准入）。

**兼容性保证**：
- `FSOS_SANDBOX_ENABLED=0` 时准入代码不编译，`updater_install` 行为与现状完全一致。
- 准入决策接口失败时走 `sandbox_admit_degraded`，不阻断安装（spec 4.5.6）。

### 2.4.2 权限系统集成（permission.h）

**集成方式**：沙盒组件调用 `permission_check(PERM_ADMIN)` 进行绕过批准权限判定，不修改 permission.h。

**改造范围**：无（仅消费既有接口）。

### 2.4.3 沙盒执行引擎集成（vm.h / vm.c）

**集成方式**：新增 `vm_run_sandbox` 扩展接口；`vm.c` 内部解释循环重构为可参数化核心函数 `vm_exec_core(code, len, policy, event_cb)`，`vm_run` 与 `vm_run_sandbox` 均委托至核心。

**改造范围**：
- `first/user/vm.h`：尾部追加 `vm_run_sandbox` 声明（需 `#include "sandbox.h"` 或前向声明 `sandbox_policy_t`）。
- `first/user/vm.c`：重构解释循环为 `vm_exec_core`，在关键指令处（PUSH_STR/PRINT_S 等可能涉及文件/网络的行为）插入 `event_cb` 钩子；新增资源计数器与超时 watchdog。

**兼容性保证**：`vm_run` 旧接口签名与语义不变（委托 `vm_exec_core(code, len, NULL, NULL)`）。

### 2.4.4 设置中心集成（settings.h / settings.c）

**集成方式**：在 `categories[]` 数组新增"安全"分类（index=7，`N_CATEGORY=8`），在 `settings_draw` switch 新增 `case 7` 渲染沙盒策略 UI。

**改造范围**：
- `first/user/settings.c`：`categories[]` 数组追加 `"安全"`；`N_CATEGORY` 改为 8；`settings_draw` 新增 `case 7` 调用 `sandbox_policy_*` 渲染与编辑；`settings_on_key`/`settings_on_mouse` 新增安全分类的事件处理。

**兼容性保证**：既有 7 个分类逻辑不变，仅追加第 8 分类。

### 2.4.5 通知与对话框集成（platform.h / gui.h）

**集成方式**：
- 沙盒组件优先调用 `platform_notify` 推送结果（结构化报告通过 `platform_notify_rich` 扩展，降级时回退 `platform_notify`）。
- 绕过批准密码二次确认复用 `gui_dialog_form`，需在 `DialogField` 尾部追加 `flags` 字段（bit0=密码隐藏）。

**改造范围**：
- `first/user/gui.h`：`DialogField` 结构尾部追加 `int flags;` 字段。
- `first/user/gui.c`：`gui_dialog_form` 渲染时按 `flags & 1` 切换 `*` 显示。
- `first/platform/platform.h`：可选追加 `platform_notify_rich(title, body, severity)` 扩展声明。
- `first/platform/platform.c`：`platform_notify_rich` 实现可先回退为 `platform_notify(body)`。

**兼容性保证**：`DialogField` 既有调用方 `flags=0`（零初始化）等价于明文，行为不变。

### 2.4.6 桌面环境集成（launcher / filemgr / shell）

**集成方式**：桌面环境发起的软件安装请求经 `sandbox_admit` 准入；待用户确认决策通过 `platform_notify` + `gui_dialog_confirm` 与用户交互。

**改造范围**：桌面环境代码**不直接改动**，准入决策由下游 `updater_install` 内部触发，桌面环境仅感知安装成功/失败结果。

### 2.4.7 审计日志底层集成（serial.h / VFS）

**集成方式**：`sandbox_audit` 模块底层通过 `serial_debug_putc` 输出审计摘要（调试用）+ `platform_save_file` 追加写入 `/var/sandbox_audit.log`（持久化）+ 内存环形缓冲（检索用）。

**改造范围**：无（仅消费既有接口）。

---

## 2.5 关键技术决策与权衡

### 2.5.1 决策一：沙盒执行引擎复用 vs 新建

**选择**：复用现有 `vm` 引擎，扩展 `vm_run_sandbox` 接口。

**理由**：
- spec 4.5.3 明确要求"复用现有 vm 沙盒执行引擎，不新建隔离引擎"。
- 现有 vm 已具备栈式字节码隔离执行能力，扩展行为采集与资源限制的成本低于新建。
- 避免引入第二套隔离引擎带来的维护负担与攻击面。

**权衡**：
- 现有 vm 指令集仅 17 条，能力有限（无文件/网络/进程指令），行为采集主要针对 PUSH_STR/PRINT_S 等可观测指令。
- 若未来需测试更复杂软件（含真实文件/网络操作），需扩展 vm 指令集，但本设计不预先扩展（YAGNI）。

### 2.5.2 决策二：审计日志持久化方式

**选择**：文本追加文件 + 内存环形缓冲双写。

**理由**：
- 文本追加简单可靠，`platform_save_file` 即可满足（无需数据库）。
- 内存环形缓冲支持快速检索（≤256 条），避免频繁文件读。
- 不可篡改要求（spec 5.6 规则 5）通过"仅追加无删除接口"满足，无需加密签名（裸机单用户环境）。

**权衡**：
- 文本格式检索效率低于二进制索引，但审计量预期低（每次安装/绕过/变更 1 条），可接受。
- 若审计量增长，可后续追加二进制索引文件，不影响当前文本格式。

### 2.5.3 决策三：同步阻塞 vs 异步回调

**选择**：`sandbox_admit` 同步阻塞（最长 65 秒），安装流程在调用点等待。

**理由**：
- 裸机单线程环境无异步事件循环基础设施。
- 安装流程本身是同步阻塞语义（`updater_install` 返回 int）。
- 65 秒上限（spec 4.1.4）可接受，超时转待用户确认。

**权衡**：
- 同步阻塞期间桌面环境无法响应其他交互，但安装场景用户预期等待。
- 若未来引入多线程，可重构为异步回调，接口签名需变更（破坏兼容），故当前选同步。

### 2.5.4 决策四：降级策略粒度

**选择**：分级降级——沙盒不可用→直接安装+告警；审计不可用→关键操作阻断/非关键降级；规则集不可用→内置最小规则集。

**理由**：
- spec 4.5.6 要求"不阻断用户安装能力"，故沙盒不可用时必须放行。
- spec 5.6 规则 2 要求"先写后执行"，故审计不可用时绕过批准必须阻断（不能无审计绕过）。
- spec 5.2.3 异常 1 要求规则集失败时"使用内置最小规则集降级判定"。

**权衡**：
- 沙盒不可用直接放行降低安全性，但符合"对内绝对自由"哲学与可用性优先原则。
- 审计不可用阻断绕过批准降低可用性，但符合"审计不丢失"硬约束。

### 2.5.5 决策五：模块划分粒度

**选择**：7 个松耦合模块（core/bypass/runner/judge/trust/policy/audit），统一 `sandbox.h` 头文件。

**理由**：
- 单一职责：每个模块独立可测试，core 仅编排不实现业务逻辑。
- 依赖单向：audit 是底层被所有人依赖，core 是顶层编排，无循环依赖。
- 统一头文件降低集成成本（安装流程仅 include `sandbox.h`）。

**权衡**：
- 7 个模块对裸机内核镜像体积有增量（预估 < 20KB），可接受。
- 若体积敏感，可合并 judge 入 runner、bypass 入 core，但降低可测试性。

---

## 2.6 异常处理与降级策略

### 2.6.1 异常分类与处理矩阵

| 异常场景 | 触发条件 | 系统行为 | 用户感知 | spec 依据 |
|---------|---------|---------|---------|----------|
| 沙盒引擎启动失败 | vm 初始化失败/不可用 | 记录告警审计，输出"测试失败-待确认"决策 | 通知"沙盒测试环境不可用，请确认是否继续" | 5.1.3 异常 1 |
| 被测软件导致沙盒崩溃 | 被测软件恶意行为致 vm 崩溃 | 自动回收隔离资源，崩溃记为高危事件，输出"测试中断-有害嫌疑" | 通知"沙盒测试因软件异常中断，建议拒绝安装" | 5.1.3 异常 2 |
| 沙盒测试超时 | 60 秒未自然结束 | 强制终止，记录超时事件，输出"测试超时-待确认" | 通知"沙盒测试超时，请确认是否继续" | 5.1.3 异常 3 |
| 行为事件采集丢失 | 采集通道异常部分丢失 | 标记报告 `complete=0`，输出"测试不完整-待确认" | 通知"沙盒测试数据不完整，请谨慎确认" | 5.1.3 异常 4 |
| 危害规则集加载失败 | 规则文件损坏/缺失 | 使用内置最小规则集降级判定，告警审计 | 通知"规则集异常，采用保守判定" | 5.2.3 异常 1 |
| 风险评级冲突 | 不同行为触发不同评级 | 取最高评级（保守判定） | 报告显示最高评级及所有触发行为 | 5.2.3 异常 2 |
| 绕过批准密码错误 | 二次确认密码错误 | 拒绝绕过，记录失败审计 | 提示"密码错误，绕过批准失败" | 5.3.3 异常 1 |
| 审计日志写入失败 | 审计系统不可用/存储满 | 阻断绕过批准；非关键操作降级内存审计+告警 | 提示"审计系统异常，绕过批准不可用" | 5.3.3 异常 2 / 5.6.3 异常 1 |
| 信任列表存储失败 | 持久化写入失败 | 回滚变更，告警 | 提示"信任列表更新失败，请重试" | 5.4.3 异常 1 |
| 信任列表重复添加 | 添加已存在软件 | 幂等处理 | 提示"该软件已在信任列表中" | 5.4.3 异常 2 |
| 策略配置非法 | 阈值零/负或白黑名单冲突 | 拒绝应用，保留旧策略 | 提示"策略配置非法：[原因]" | 5.5.3 异常 1 |
| 策略持久化失败 | 策略写入失败 | 回滚至旧策略，告警 | 提示"策略保存失败，已恢复原配置" | 5.5.3 异常 2 |
| 审计检索超时 | 审计量过大检索超时 | 返回部分结果 | 提示"结果过多，请缩小范围" | 5.6.3 异常 2 |
| 沙盒组件初始化失败 | sandbox_init 部分失败 | 加载默认值，标记可用 | 告警通知，安装流程走降级 | 4.5.6 |
| VFS 不可写 | platform_save_file 返回 -1 | 配置/审计降级内存模式 | 告警"持久化不可用，配置重启丢失" | 1.2.6 约束 |

### 2.6.2 降级路径汇总

```plantuml
@startuml
skinparam shadowing false
title 沙盒降级决策树

start
:安装流程请求 sandbox_admit;
if (sandbox_is_available()?) then (否)
    :路径A: sandbox_admit_degraded;
    :直接允许安装 + 告警审计;
    stop
else (是)
    :执行准入编排;
    if (vm 引擎可用?) then (否)
        :路径B: 测试失败降级;
        :输出待确认 + 告警审计;
        stop
    else (是)
        :执行沙盒测试;
        if (测试完成?) then (是)
            :危害判定;
            if (规则集可用?) then (否)
                :路径C: 内置最小规则集降级;
            else (是)
            endif
            :输出决策;
            stop
        else (否, 超时/崩溃/不完整)
            :路径D: 测试异常降级;
            :输出待确认 + 异常审计;
            stop
        endif
    endif
endif

@enduml
```

### 2.6.3 审计先写后执行保证

绕过批准与准入决策的审计前置通过以下机制保证：
1. `sandbox_bypass_request` 内部：先调 `sandbox_audit_write`，**返回 1 后**才输出允许安装决策；返回 0 则拒绝绕过并阻断。
2. `sandbox_admit` 内部：决策生成后先调 `sandbox_audit_write` 记录准入决策事件，**返回 1 后**才向安装流程返回决策；返回 0 则返回降级决策。
3. 审计写入失败时，关键操作（绕过批准、有害拒绝）阻断，非关键操作（无害允许）降级为内存审计 + 告警但仍放行（避免阻断正常安装）。

---

## 2.7 测试策略

### 2.7.1 测试分层

| 层级 | 测试对象 | 测试方法 | 覆盖目标 |
|------|---------|---------|---------|
| 单元测试 | sandbox_judge 规则匹配 | 构造事件流+规则集，断言判定结论与评级 | 规则匹配正确性、风险评级聚合、白黑名单 |
| 单元测试 | sandbox_policy_validate | 构造非法策略，断言校验结果与原因 | 阈值零/负、白黑名单冲突 |
| 单元测试 | sandbox_trust_match | 构造信任列表，断言匹配结果 | 匹配正确性、≤100ms 性能 |
| 单元测试 | sandbox_audit_write/query | 写入事件后检索，断言匹配 | 追加写入、多维检索、环形缓冲 |
| 集成测试 | sandbox_admit 全流程 | 构造不同软件包，断言决策结果 | 状态机全分支、降级路径 |
| 集成测试 | vm_run_sandbox 行为采集 | 构造含文件/网络行为的字节码，断言事件流 | 行为钩子、资源限制、超时 |
| 集成测试 | sandbox_bypass_request | 模拟管理员/普通用户，断言绕过结果 | 权限校验、密码确认、审计前置 |
| 端到端测试 | updater_install + sandbox | 触发安装，断言准入决策介入 | 安装流程集成、降级开关 |
| 回归测试 | 既有功能不破坏 | `FSOS_SANDBOX_ENABLED=0` 构建+验证 | 向后兼容 |

### 2.7.2 关键测试用例

**TC-01 信任列表免测**：软件在信任列表 → `sandbox_admit` 返回 `ALLOW` + `reason=TRUSTED`，不启动测试。
**TC-02 无害软件自动信任**：测试结论无害 → 自动加入信任列表 + 审计记录 + 返回 `ALLOW`。
**TC-03 有害软件拒绝**：测试结论有害 → 返回 `DENY`，不自动安装。
**TC-04 管理员绕过有害**：有害 + 管理员绕过批准（密码正确）→ 审计写入成功 → 返回 `ALLOW`。
**TC-05 普通用户绕过拒绝**：普通用户绕过 → 返回失败 + 提示权限不足。
**TC-06 绕过密码错误**：管理员绕过 + 密码错误 → 返回失败 + 失败审计。
**TC-07 审计失败阻断绕过**：模拟审计写入失败 + 绕过批准 → 返回失败 + 阻断安装。
**TC-08 沙盒不可用降级**：`sandbox_is_available()=0` → `sandbox_admit_degraded` 放行 + 告警审计。
**TC-09 测试超时**：构造永不 HALT 的字节码 → 60 秒后强制终止 → `verdict=TIMEOUT`。
**TC-10 资源超限**：构造高频指令字节码 → 超过 CPU 阈值 → 限制 + 记录 `RESOURCE_EXCEED` 事件。
**TC-11 沙盒重置**：测试后检查沙盒工作目录 → 已删除，VM 状态已重置。
**TC-12 策略白黑名单互斥**：同一行为同时在白黑名单 → `sandbox_policy_validate` 返回 0 + 原因。
**TC-13 策略变更不影响进行中测试**：测试进行中变更策略 → 当前测试沿用旧策略至完成。
**TC-14 规则集降级**：规则文件损坏 → 使用内置最小规则集 + 告警审计。
**TC-15 向后兼容**：`FSOS_SANDBOX_ENABLED=0` 构建 → `updater_install` 行为与现状一致。

### 2.7.3 验证命令

```bash
# 构建（含沙盒组件）
python first/tools/fsos.py build

# 验证（含回归）
python first/tools/fsos.py verify --timeout 25 --no-gdb

# 关闭沙盒构建（回归测试）
# 需在 CMake 传入 -DFSOS_SANDBOX_ENABLED=0 或在 fsos.py 增加对应开关
```

### 2.7.4 测试数据准备

- **无害软件包**：构造仅含算术指令的 `.vm` 字节码（PUSH_I4/ADD/PRINT_I/HALT）。
- **有害软件包**：构造触发黑名单行为的字节码（如模拟越界访问）。
- **可疑软件包**：构造触发中风险规则但非黑名单的字节码。
- **超时软件包**：构造 `JMP 0` 无限循环字节码。
- **规则集文件**：构造含 3-5 条规则的 `/var/sandbox_rules.rules` 测试样本。

---

## 2.8 文件清单与落地顺序

### 2.8.1 新增文件

| 文件路径 | 职责 | 优先级 |
|---------|------|--------|
| `first/user/sandbox.h` | 统一对外接口聚合头文件 | P0 |
| `first/user/sandbox_core.c` / `.h` | 准入编排 | P0 |
| `first/user/sandbox_runner.c` / `.h` | 测试执行 | P0 |
| `first/user/sandbox_judge.c` / `.h` | 危害判定 | P0 |
| `first/user/sandbox_trust.c` / `.h` | 信任列表 | P1 |
| `first/user/sandbox_policy.c` / `.h` | 策略配置 | P1 |
| `first/user/sandbox_audit.c` / `.h` | 审计日志 | P0 |
| `first/user/sandbox_bypass.c` / `.h` | 绕过批准 | P1 |

### 2.8.2 改动文件

| 文件路径 | 改动内容 | 优先级 |
|---------|---------|--------|
| `first/user/vm.h` / `vm.c` | 新增 `vm_run_sandbox`，重构解释循环 | P0 |
| `first/user/updater.c` | `updater_install` 入口插入 `sandbox_admit` | P1 |
| `first/user/settings.c` | 新增"安全"分类与策略 UI | P2 |
| `first/user/gui.h` / `gui.c` | `DialogField` 追加 `flags` 字段 | P1 |
| `first/CMakeLists.txt` | 新增 `FSOS_SANDBOX_ENABLED` 选项（默认 ON） | P0 |

### 2.8.3 落地顺序建议

1. **P0 基础层**：`sandbox.h` + `sandbox_audit` + `sandbox_judge` + `vm_run_sandbox` 扩展 + CMake 开关。
2. **P0 编排层**：`sandbox_core` + `sandbox_runner`（依赖 P0 基础层）。
3. **P1 管理层**：`sandbox_trust` + `sandbox_policy` + `sandbox_bypass` + `updater.c` 集成 + `gui.h` 扩展。
4. **P2 表现层**：`settings.c` 安全分类 UI。
5. **验证**：每完成一个 P 级别运行 `fsos.py build` + `verify` 确保不破坏现有功能。

---

> **文档版本**：v1.0
> **生成时间**：2026-10-02
> **依据需求规格**：`.codeartsdoer/specs/sandbox_security/spec.md` v1.0
> **设计范围**：本设计仅描述架构与接口，不包含详细代码实现。编码任务规划由 spec-task-agent 后续生成 `tasks.md` 承接。
# 软件沙盒安全机制 编码任务规划

> 本文档将 `design.md` 中的技术设计方案转化为可执行、可验收的任务清单。
> 依据：`.codeartsdoer/specs/sandbox_security/spec.md` v1.0 + `design.md` v1.0
> 技术栈：C（freestanding 裸机）/ snake_case 命名 / FSOS first/user 模块族
> 任务排列原则：被依赖者在前；按 P0 基础层 → P0 编排层 → P1 管理层 → P2 表现层 → 测试验证 顺序推进

---

## 1. 搭建沙盒基础设施与构建开关

**写作指导**：本组任务为所有沙盒模块的前置依赖，必须最先完成。包含统一头文件骨架、CMake 编译开关、公共类型定义，确保后续模块有统一的接口聚合点与编译控制能力。

### 1.1 创建统一对外接口头文件骨架
- [ ] 创建 `first/user/sandbox.h`，聚合所有沙盒模块对外接口声明
- [ ] 在 `sandbox.h` 中定义编译常量：`SANDBOX_TEST_TIMEOUT_SEC=60`、`SANDBOX_AUDIT_RING_SIZE=256`、`SANDBOX_MAX_EVENTS=1024`、`SANDBOX_TRUST_MAX=128`
- [ ] 在 `sandbox.h` 中定义公共类型：`sandbox_package_t`（id/source/checksum/path）、`sandbox_admit_result_t`、`sandbox_admit_reason_t`、`sandbox_admit_decision_t`（依据 design 2.2.2.2）
- [ ] 在 `sandbox.h` 中定义事件类型：`sandbox_event_type_t`、`sandbox_event_t`、`sandbox_verdict_t`、`sandbox_test_report_t`（依据 design 2.2.2.3）
- [ ] 在 `sandbox.h` 中定义策略类型：`sandbox_policy_t`（cpu/memory/disk/network 阈值 + whitelist/blacklist 二维数组）
- [ ] 在 `sandbox.h` 中以 `#include <stdint.h>` 起头，加 `#ifndef SANDBOX_H` 头文件守卫
- [ ] 验收：`sandbox.h` 可被空 `.c` 文件 `#include` 通过编译，所有类型定义无重复、无循环依赖

### 1.2 配置 CMake 沙盒编译开关
- [ ] 在 `first/CMakeLists.txt` 中新增 `option(FSOS_SANDBOX_ENABLED "Enable sandbox security" ON)` 选项
- [ ] 新增编译定义 `add_compile_definitions(FSOS_SANDBOX_ENABLED=$<BOOL:${FSOS_SANDBOX_ENABLED}>)`，使宏在所有源文件可见
- [ ] 在 CMake 中将后续新增的 `sandbox_*.c` 源文件加入 user 模块编译列表（受 `if(FSOS_SANDBOX_ENABLED)` 包裹）
- [ ] 验收：`FSOS_SANDBOX_ENABLED=OFF` 时构建产物与现状完全一致；`ON` 时（默认）编译通过

### 1.3 增设沙盒持久化路径约定
- [ ] 确认 `first/platform/path.h` 中 `path_get_temp()` 返回 `/tmp` 可用作沙盒工作根
- [ ] 在 `sandbox.h` 中以宏定义持久化路径常量：`SANDBOX_TRUST_FILE="/var/sandbox_trust.list"`、`SANDBOX_POLICY_FILE="/var/sandbox_policy.cfg"`、`SANDBOX_AUDIT_FILE="/var/sandbox_audit.log"`、`SANDBOX_RULES_FILE="/var/sandbox_rules.rules"`
- [ ] 验收：路径常量在编译期可被所有 sandbox_*.c 引用，不与既有路径冲突

---

## 2. 实现审计日志模块（sandbox_audit）

**写作指导**：审计模块是底层基础，被所有其他沙盒模块依赖（先写后执行原则），必须先于 trust/policy/bypass/core 实现。依据 design 2.2.2.8 与 2.6.3。

### 2.1 创建审计模块头文件
- [ ] 创建 `first/user/sandbox_audit.h`，定义 `sandbox_audit_type_t` 枚举（TEST/ADMIT/BYPASS/TRUST_CHANGE/POLICY_CHANGE）
- [ ] 定义 `sandbox_audit_event_t` 结构（type/operator/target_software/timestamp/decision_result/test_verdict/bypass_reason/change_diff）
- [ ] 定义 `sandbox_audit_filter_t` 检索过滤器（time_start/time_end/operator_filter/software_filter/type_filter）
- [ ] 声明 `int sandbox_audit_write(const sandbox_audit_event_t* event);` 与 `int sandbox_audit_query(const sandbox_audit_filter_t* filter, sandbox_audit_event_t* results_out, int max_count);`
- [ ] 声明 `int sandbox_audit_init(void);`（模块初始化，加载已有日志至环形缓冲）
- [ ] 验收：头文件可独立编译通过，类型与 design 2.2.2.8 完全一致

### 2.2 实现审计内存环形缓冲
- [ ] 创建 `first/user/sandbox_audit.c`，定义 `static sandbox_audit_event_t g_audit_ring[SANDBOX_AUDIT_RING_SIZE]` 与 `static int g_audit_head/g_audit_count`
- [ ] 实现 `sandbox_audit_write`：将 event 复制至环形缓冲（覆盖最旧条目当满），更新 head/count
- [ ] 实现 `sandbox_audit_query`：遍历环形缓冲按 filter 多维匹配（时间范围/操作者/软件/类型），结果写入 results_out，返回匹配条目数；超时返回 -1
- [ ] 验收：写入 256+1 条后最旧条目被覆盖；按各维度过滤返回正确子集

### 2.3 实现审计持久化追加写入
- [ ] 在 `sandbox_audit_write` 中追加文件持久化：构造文本行 `timestamp|type|operator|software|result|verdict|reason|diff`，调用 `platform_save_file` 追加写入 `SANDBOX_AUDIT_FILE`
- [ ] 处理 `platform_save_file` 返回 -1（VFS 不可写）情况：降级为仅内存环形缓冲，置 `static int g_audit_persist_disabled=1` 标志，首次降级时通过 `serial_debug_putc` 输出告警
- [ ] 实现 `sandbox_audit_init`：尝试读取 `SANDBOX_AUDIT_FILE` 加载至环形缓冲（若 VFS 可读）；失败时缓冲为空不阻断
- [ ] 验收：VFS 可写时事件落盘且重启后可加载；VFS 不可写时仅内存且告警一次

### 2.4 保证审计不可篡改与先写后执行语义
- [ ] 确认 `sandbox_audit.c` 仅暴露 `sandbox_audit_write`/`sandbox_audit_query`/`sandbox_audit_init`，无修改/删除接口（满足 spec 5.6 规则 5）
- [ ] 在 `sandbox_audit_write` 文档注释中明确"先写后执行"契约：调用方必须在 write 返回 1 后方可执行后续关键动作
- [ ] 验收：grep 确认无 `audit_update`/`audit_delete` 等接口；头文件仅 3 个对外函数

---

## 3. 实现策略配置模块（sandbox_policy）

**写作指导**：策略模块为 judge（白黑名单）与 runner（资源配额）提供配置输入，须先于二者实现。依据 design 2.2.2.7 与 spec 5.5。

### 3.1 创建策略模块头文件与默认策略
- [ ] 创建 `first/user/sandbox_policy.h`，include `sandbox.h` 获取 `sandbox_policy_t`
- [ ] 声明 `void sandbox_policy_default(sandbox_policy_t* policy_out);`、`int sandbox_policy_load(sandbox_policy_t* policy_out);`、`int sandbox_policy_save(const sandbox_policy_t* policy, const char* operator_name);`、`int sandbox_policy_validate(const sandbox_policy_t* policy, char* err_out, int err_size);`
- [ ] 验收：头文件类型与 design 2.2.2.7 一致

### 3.2 实现默认策略与合法性校验
- [ ] 创建 `first/user/sandbox_policy.c`，实现 `sandbox_policy_default`：填充 cpu=25/memory=128/disk=50/network=1024（spec 4.1.3 默认值），whitelist/blacklist 清空
- [ ] 实现 `sandbox_policy_validate`：校验 cpu∈[1,100]、memory∈[1,1024]、disk∈[1,1024]、network∈[1,10240]；校验 whitelist 与 blacklist 无交集（任一项同时存在则非法）；非法时填充 err_out 具体原因并返回 0
- [ ] 验收：默认策略校验返回 1；阈值 0/负/超上限返回 0 + 原因；白黑名单冲突返回 0 + 原因

### 3.3 实现策略持久化加载与保存
- [ ] 实现 `sandbox_policy_load`：读取 `SANDBOX_POLICY_FILE` 文本键值对（`cpu=25\nmemory=128\n...`），解析填充 policy_out；文件不存在或解析失败时调用 `sandbox_policy_default` 降级
- [ ] 实现 `sandbox_policy_save`：先调 `permission_check(PERM_ADMIN)` 校验管理员权限，失败返回 0；调 `sandbox_policy_validate`，非法返回 0；构造文本写入 `SANDBOX_POLICY_FILE`；写入成功后调用 `sandbox_audit_write` 记录 POLICY_CHANGE 事件（change_diff 填充前后差异）
- [ ] 处理持久化失败：`platform_save_file` 返回 -1 时回滚至旧策略（内存中保留旧值），告警审计
- [ ] 验收：保存后重启加载得一致策略；非管理员保存返回 0；非法策略不落盘

### 3.4 实现策略待生效机制
- [ ] 在 `sandbox_policy.c` 定义 `static sandbox_policy_t g_policy_active` 与 `static sandbox_policy_t g_policy_pending` 与 `static int g_test_in_progress` 标志
- [ ] `sandbox_policy_save` 时若 `g_test_in_progress=1` 则写入 pending 不立即切换 active；提供 `sandbox_policy_notify_test_done(void)` 内部函数将 pending 原子切换为 active
- [ ] 验收：测试进行中保存策略不立即生效；测试结束后下次加载得新策略（spec 5.5 规则 7）

---

## 4. 实现危害判定模块（sandbox_judge）

**写作指导**：judge 是纯逻辑模块，输入事件流+规则集+策略，输出结论与评级。依赖 policy（白黑名单）。依据 design 2.2.2.4 与 spec 5.2。

### 4.1 创建危害判定头文件与规则集类型
- [ ] 创建 `first/user/sandbox_judge.h`，定义 `sandbox_rule_t`（trigger_event/pattern/risk_level/is_harmful）与 `sandbox_ruleset_t`（rules[64]/rule_count）
- [ ] 声明 `int sandbox_judge(const sandbox_event_t* events, int event_count, const sandbox_ruleset_t* rules, const sandbox_policy_t* policy, sandbox_verdict_t* verdict_out, char* risk_out);`
- [ ] 声明 `int sandbox_rules_load(const char* path, sandbox_ruleset_t* rules_out);` 与 `void sandbox_rules_builtin_minimal(sandbox_ruleset_t* rules_out);`
- [ ] 验收：头文件类型与 design 2.2.2.4 一致

### 4.2 实现规则集加载与内置最小规则集
- [ ] 创建 `first/user/sandbox_judge.c`，实现 `sandbox_rules_load`：逐行解析 `SANDBOX_RULES_FILE`（格式 `trigger_event|pattern|risk_level|is_harmful`）填充 rules_out；失败时调 `sandbox_rules_builtin_minimal` 降级
- [ ] 实现 `sandbox_rules_builtin_minimal`：填充 3-5 条保守规则（如 BOUNDARY_VIOLATION→high/harmful、RESOURCE_EXCEED→medium/suspicious）
- [ ] 验收：规则文件损坏时降级为内置规则集且不崩溃（spec 5.2.3 异常 1）

### 4.3 实现危害判定主逻辑
- [ ] 实现 `sandbox_judge`：遍历 events，对每个事件先查 policy->blacklist（命中直接 verdict=HARMFUL），再查 policy->whitelist（命中跳过告警），再遍历 rules 前缀匹配 pattern
- [ ] 多行为触发不同评级时取最高（low<medium<high<critical，保守判定，spec 5.2.3 异常 2）
- [ ] 规则集为空（rule_count=0）时返回 0 并使用内置最小规则集降级判定
- [ ] 输出 verdict_out（HARMLESS/SUSPICIOUS/HARMFUL）与 risk_out（"low"/"medium"/"high"/"critical"）
- [ ] 验收：黑名单行为→HARMFUL；白名单行为→不触发告警；多评级取最高；空规则集降级返回 0

---

## 5. 扩展 VM 沙盒执行引擎（vm_run_sandbox）

**写作指导**：不改动原 `vm_run` 接口，新增 `vm_run_sandbox` 扩展，重构解释循环为可参数化核心。依据 design 2.4.3 与 2.2.2.9。此任务为 sandbox_runner 的前置依赖。

### 5.1 重构 vm.c 解释循环为可参数化核心
- [ ] 在 `first/user/vm.c` 中将原 `vm_run` 的解释循环体提取为 `static int vm_exec_core(const uint8_t* code, int len, const sandbox_policy_t* policy, void (*event_cb)(sandbox_event_type_t, const char*, uint32_t))`
- [ ] 改造原 `vm_run` 为 `return vm_exec_core(code, len, NULL, NULL);`，保持签名与语义完全不变（向后兼容）
- [ ] 在 `vm_exec_core` 关键指令处（PUSH_STR/PRINT_S 等可观测行为）插入 `if (event_cb) event_cb(...)` 钩子调用
- [ ] 验收：`vm_run` 行为与现状完全一致（终端 `vm` 命令仍正常）；`event_cb=NULL` 时 `vm_exec_core` 等价于 `vm_run`

### 5.2 新增 vm_run_sandbox 扩展接口声明
- [ ] 在 `first/user/vm.h` 尾部追加 `vm_run_sandbox` 声明，前向声明 `sandbox_policy_t` 与 `sandbox_event_type_t`（或 `#include "sandbox.h"`）
- [ ] 声明签名：`int vm_run_sandbox(const uint8_t* code, int len, const sandbox_policy_t* policy, void (*event_cb)(sandbox_event_type_t type, const char* detail, uint32_t resource_value));`
- [ ] 验收：`vm.h` 可被既有调用方 include 无破坏；新接口可被 sandbox_runner 调用

### 5.3 实现资源限制与超时 watchdog
- [ ] 在 `vm_exec_core` 中新增资源计数器：指令执行计数（CPU 代理）、字符串累积长度（内存代理）、PRINT 输出字节数（磁盘代理）
- [ ] 当 policy 非空且计数超阈值时，通过 event_cb 上报 `SANDBOX_EVENT_RESOURCE_EXCEED` 并限制后续执行（暂停/跳过指令）
- [ ] 新增超时 watchdog：在解释循环每条指令前检查 `g_vm_tick - start_tick > SANDBOX_TEST_TIMEOUT_SEC* ticks_per_sec`，超时强制返回 VM_ERROR
- [ ] 实现 `vm_run_sandbox`：委托 `vm_exec_core(code, len, policy, event_cb)`，返回其结果
- [ ] 验收：超时字节码（JMP 0 无限循环）60 秒后被强制终止；超阈值指令触发 RESOURCE_EXCEED 事件

### 5.4 实现 VM 状态重置
- [ ] 在 `vm_exec_core` 退出前（无论正常/异常）重置栈指针、g_vm_col/g_vm_row 全局变量至初始值
- [ ] 验收：连续两次 `vm_run_sandbox` 调用互不污染；测试后 VM 状态干净（spec 5.1 规则 6）

---

## 6. 实现测试执行模块（sandbox_runner）

**写作指导**：runner 封装 vm_run_sandbox，注入行为采集回调，组装测试报告。依赖 policy（配额）与 vm 扩展。依据 design 2.2.2.3 与 2.1.3.3。

### 6.1 创建测试执行模块头文件
- [ ] 创建 `first/user/sandbox_runner.h`，include `sandbox.h` 与 `sandbox_policy.h`
- [ ] 声明 `int sandbox_test_run(const sandbox_package_t* pkg, const sandbox_policy_t* policy, sandbox_test_report_t* report_out);`
- [ ] 声明 `int sandbox_reset(void);`（沙盒环境重置，清除工作目录副作用）
- [ ] 验收：头文件可独立编译通过

### 6.2 实现行为事件采集回调
- [ ] 创建 `first/user/sandbox_runner.c`，定义 `static sandbox_event_t g_events[SANDBOX_MAX_EVENTS]` 与 `static int g_event_count`
- [ ] 实现 `static void sandbox_event_callback(sandbox_event_type_t type, const char* detail, uint32_t resource_value)`：将事件追加至 g_events（超 1024 时停止追加并置 `g_event_overflow=1`），填充 timestamp
- [ ] 验收：VM 钩子触发的事件被完整采集；超 1024 事件标记溢出

### 6.3 实现沙盒测试主流程
- [ ] 实现 `sandbox_test_run`：初始化 g_events/g_event_count 为空；记录开始时间戳；读取 pkg->path 字节码至内存缓冲
- [ ] 调用 `vm_run_sandbox(code, len, policy, sandbox_event_callback)`，捕获返回码
- [ ] 根据返回码与 g_event_overflow 填充 report_out：VM_HALT→verdict 待 judge 填充（暂置 HARMLESS 占位）；VM_ERROR→verdict=FAILED；超时→verdict=TIMEOUT；g_event_overflow→complete=0/verdict=INCOMPLETE
- [ ] 填充 report_out->events/event_count/duration_sec/timestamp/complete
- [ ] 调用 `sandbox_reset` 清除沙盒工作目录副作用
- [ ] 返回 1=测试完成（查看 verdict）；0=启动失败（字节码读取失败等）
- [ ] 验收：无害字节码→报告含事件清单+耗时；超时字节码→verdict=TIMEOUT；读取失败→返回 0

### 6.4 实现沙盒环境重置
- [ ] 实现 `sandbox_reset`：删除沙盒工作目录（`/tmp/sandbox_<pid>` 下所有文件，通过 VFS 接口或内存清零模拟）；重置 g_events
- [ ] 验收：测试后调用 sandbox_reset，工作目录无残留，g_events 清空（spec 5.1 规则 6 禁止项）

---

## 7. 实现信任列表模块（sandbox_trust）

**写作指导**：信任列表 CRUD + 持久化 + 自动加入。依赖 audit（变更审计）与 VFS。依据 design 2.2.2.6 与 spec 5.4。

### 7.1 创建信任列表模块头文件
- [ ] 创建 `first/user/sandbox_trust.h`，定义 `sandbox_trust_source_t` 枚举（SYSTEM/USER_ADD/AUTO）与 `sandbox_trust_entry_t` 结构（package_id/source/add_timestamp/operator）
- [ ] 声明 `int sandbox_trust_query(sandbox_trust_entry_t* list_out, int max_count);`、`int sandbox_trust_match(const char* package_id);`、`int sandbox_trust_add(const char* package_id, sandbox_trust_source_t source, const char* operator_name);`、`int sandbox_trust_remove(const char* package_id, const char* operator_name);`、`int sandbox_trust_auto_add(const char* package_id);`、`int sandbox_trust_init(void);`
- [ ] 验收：头文件类型与 design 2.2.2.6 一致

### 7.2 实现信任列表内存常驻与匹配
- [ ] 创建 `first/user/sandbox_trust.c`，定义 `static sandbox_trust_entry_t g_trust_list[SANDBOX_TRUST_MAX]` 与 `static int g_trust_count`
- [ ] 实现 `sandbox_trust_match`：O(n) 线性扫描 g_trust_list 比对 package_id，返回 1=在/0=不在
- [ ] 实现 `sandbox_trust_query`：拷贝 g_trust_list 至 list_out（上限 max_count），返回实际条目数
- [ ] 验收：128 条列表匹配耗时 < 100ms（spec 4.1.2）；查询返回完整列表

### 7.3 实现信任列表增删与权限校验
- [ ] 实现 `sandbox_trust_add`：先 `permission_check(PERM_ADMIN)`，失败返回 0；检查重复（幂等，已存在返回 0 但不报错）；追加至 g_trust_list 满则拒绝；持久化 + 审计
- [ ] 实现 `sandbox_trust_remove`：先 `permission_check(PERM_ADMIN)`；查找并移除条目（数组前移）；持久化 + 审计
- [ ] 实现 `sandbox_trust_auto_add`：以 source=AUTO、operator="system" 调用内部添加逻辑（无需管理员权限，由 core 在测试通过后调用）
- [ ] 每次变更后调用 `sandbox_audit_write` 记录 TRUST_CHANGE 事件
- [ ] 验收：普通用户 add/remove 返回 0；管理员可增删；重复 add 幂等；自动加入无权限要求

### 7.4 实现信任列表持久化
- [ ] 实现 `sandbox_trust_init`：读取 `SANDBOX_TRUST_FILE`（格式 `package_id|source|timestamp|operator`）逐行解析加载至 g_trust_list；失败时列表为空不阻断
- [ ] 增删后构造文本行追加/重写 `SANDBOX_TRUST_FILE`（`platform_save_file`）；失败时回滚内存变更 + 告警审计（spec 5.4.3 异常 1）
- [ ] 验收：重启后信任列表可加载；持久化失败时内存回滚

---

## 8. 实现绕过批准模块（sandbox_bypass）

**写作指导**：绕过批准编排权限校验→密码二次确认→审计前置→放行，体现"对内绝对自由"。依赖 audit/permission/gui_dialog。依据 design 2.2.2.5 与 2.1.3.2。

### 8.1 创建绕过批准模块头文件
- [ ] 创建 `first/user/sandbox_bypass.h`，include `sandbox.h`
- [ ] 声明 `int sandbox_bypass_request(const sandbox_package_t* pkg, sandbox_verdict_t verdict, char* reason_out, int reason_size);`
- [ ] 验收：头文件签名与 design 2.2.2.5 一致

### 8.2 实现权限校验与密码二次确认
- [ ] 创建 `first/user/sandbox_bypass.c`，实现 `sandbox_bypass_request`：先调 `permission_check(PERM_ADMIN)`，失败返回 0 + 提示权限不足（spec 5.3 规则 1）
- [ ] 弹出 `gui_dialog_form` 收集密码字段（flags bit0=1 隐藏）+ 理由字段（可为空）；用户取消返回 0
- [ ] 校验密码（复用既有认证逻辑或简单比对管理员密码常量）；错误返回 0 + 记录失败审计（spec 5.3.3 异常 1）
- [ ] 验收：普通用户返回 0；管理员密码正确继续；密码错误返回 0 + 失败审计

### 8.3 实现审计前置与放行
- [ ] 密码正确后构造 `sandbox_audit_event_t`（type=BYPASS、operator=当前用户、target_software=pkg->id、test_verdict=verdict、bypass_reason=理由）
- [ ] 调用 `sandbox_audit_write`，**返回 1 后**方可将 reason 拷贝至 reason_out 并返回 1（放行）
- [ ] 审计写入失败（返回 0）时返回 0 + 阻断安装 + 提示"审计系统异常"（spec 5.3.3 异常 2 / 5.6.3 异常 1）
- [ ] 验收：审计成功→返回 1 放行；审计失败→返回 0 阻断；先写后执行顺序不可颠倒

---

## 9. 实现准入编排模块（sandbox_core）

**写作指导**：core 是顶层编排，串联 trust→bypass→runner→judge→audit 全流程，输出准入决策。依赖前述所有模块。依据 design 2.1.3.1 状态机与 2.2.2.2。

### 9.1 创建准入编排模块头文件
- [ ] 创建 `first/user/sandbox_core.h`，include `sandbox.h`
- [ ] 声明 `int sandbox_init(void);`、`int sandbox_is_available(void);`、`int sandbox_admit(const sandbox_package_t* pkg, sandbox_admit_decision_t* decision);`、`int sandbox_admit_degraded(const sandbox_package_t* pkg);`
- [ ] 验收：头文件签名与 design 2.2.2.1/2.2.2.2 一致

### 9.2 实现沙盒初始化与可用性
- [ ] 创建 `first/user/sandbox_core.c`，定义 `static int g_sandbox_available=0` 全局可用性标志
- [ ] 实现 `sandbox_init`：依次调用 `sandbox_audit_init`、`sandbox_trust_init`、`sandbox_policy_load`、`sandbox_rules_load`；任一失败不阻断，仅告警审计；全部成功置 g_sandbox_available=1，部分失败置 1（降级可用）
- [ ] 实现 `sandbox_is_available`：返回 g_sandbox_available
- [ ] 验收：init 部分失败仍返回 1（可用）；is_available 反映真实状态（spec 4.5.6）

### 9.3 实现准入决策状态机
- [ ] 实现 `sandbox_admit`：CheckAvailable→不可用返回 0（调用方走 degraded）
- [ ] CheckTrust：调 `sandbox_trust_match(pkg->id)`，命中填充 decision（result=ALLOW/reason=TRUSTED）→审计→返回 1
- [ ] CheckBypass：检查请求是否携带绕过令牌（本次设计简化为参数标志或全局令牌），有则 result=ALLOW/reason=BYPASS→审计→返回 1
- [ ] RunTest：调 `sandbox_test_run`，返回 0→decision=CONFIRM/reason=DEGRADED；正常→调 `sandbox_judge` 填充 verdict
- [ ] Judge 分支：HARMLESS→ALLOW/TEST_PASS + `sandbox_trust_auto_add`；HARMFUL→DENY/TEST_HARMFUL；SUSPICIOUS→CONFIRM/TEST_SUSPICIOUS
- [ ] 异常分支：TIMEOUT/FAILED/INCOMPLETE→CONFIRM/DEGRADED
- [ ] 决策生成后先调 `sandbox_audit_write`（type=ADMIT），返回 1 后填充 decision->timestamp 并返回 1；审计失败返回 0
- [ ] 验收：全状态机分支覆盖（信任免测/绕过/无害/有害/可疑/超时/失败/不完整/降级）

### 9.4 实现降级准入路径
- [ ] 实现 `sandbox_admit_degraded`：构造审计事件（type=ADMIT、decision_result="allow_degraded"、reason=DEGRADED）调 `sandbox_audit_write`；返回 1=已放行（含告警审计），0=审计写入失败
- [ ] 验收：沙盒不可用时调用 degraded 直接放行 + 告警审计（spec 4.5.6 不阻断安装）

---

## 10. 集成安装流程准入决策

**写作指导**：在 updater_install 入口插入 sandbox_admit 调用，受 FSOS_SANDBOX_ENABLED 宏控制。依据 design 2.4.1。

### 10.1 在 updater_install 入口插入准入检查
- [ ] 在 `first/user/updater.c` 的 `updater_install` 函数入口处，用 `#if FSOS_SANDBOX_ENABLED` 包裹插入准入逻辑
- [ ] 构造 `sandbox_package_t`（从 package_path 推导 id/source/checksum/path）
- [ ] 调用 `sandbox_is_available()`：可用→`sandbox_admit`；不可用→`sandbox_admit_degraded`
- [ ] 根据 decision.result：ALLOW→继续原安装逻辑；DENY→返回非 0 错误码；CONFIRM→通过 `gui_dialog_confirm` 询问用户，确认→继续，取消→返回错误
- [ ] `#else` 分支保持原 `updater_install` 逻辑不变（回归兼容）
- [ ] 验收：`FSOS_SANDBOX_ENABLED=0` 时 updater_install 行为与现状完全一致；=1 时准入决策介入安装

### 10.2 在 updater_run 的 STAGE_INSTALL 阶段插入准入
- [ ] 在 `first/user/updater.c` 的 `updater_run` 状态机 `STAGE_INSTALL` 阶段入口，同样用宏包裹插入 `sandbox_admit` 调用
- [ ] 准入拒绝时将状态机转至 STAGE_FAILED 而非继续安装
- [ ] 验收：9 阶段状态机枚举不变；准入拒绝转 FAILED；宏关闭时状态机与现状一致

---

## 11. 扩展 GUI 对话框支持密码字段

**写作指导**：在 DialogField 尾部追加 flags 字段（bit0=密码隐藏），向后兼容。依据 design 2.4.5。

### 11.1 扩展 DialogField 结构
- [ ] 在 `first/user/gui.h` 的 `DialogField` 结构尾部追加 `int flags;` 字段（bit0=密码隐藏显示 `*`）
- [ ] 确认既有调用方零初始化时 flags=0 等价于明文（ABI 兼容）
- [ ] 验收：既有 installer 等调用方无需修改即可正常编译运行

### 11.2 修改 gui_dialog_form 渲染逻辑
- [ ] 在 `first/user/gui.c` 的 `gui_dialog_form` 渲染字段值时，按 `field.flags & 1` 切换：为 1 时显示等长 `*`，为 0 时显示明文
- [ ] 输入处理保持不变（仍写入缓冲原字符，仅显示替换）
- [ ] 验收：flags=0 明文显示；flags=1 密码显示 `*`；输入缓冲内容正确

---

## 12. 集成设置中心安全分类

**写作指导**：在 settings 新增"安全"分类，渲染沙盒策略编辑 UI。依据 design 2.4.4。此为 P2 表现层，可最后实现。

### 12.1 新增安全分类占位
- [ ] 在 `first/user/settings.c` 的 `categories[]` 数组尾部追加 `"安全"`，`N_CATEGORY` 宏改为 8
- [ ] 在 `settings_draw` 的 switch 新增 `case 7`，先实现分类标题占位渲染
- [ ] 验收：设置中心左栏出现"安全"分类；点击进入右栏显示分类名（既有 7 分类不受影响）

### 12.2 实现沙盒策略编辑 UI
- [ ] 在 `case 7` 渲染中调用 `sandbox_policy_load` 获取当前策略，显示 CPU/内存/磁盘/网络阈值（复用 theme 渲染栈）
- [ ] 提供阈值编辑控件（滑块或数字输入，复用既有控件原语）；白/黑名单编辑通过 `gui_dialog_form` 表单
- [ ] 在 `settings_on_key`/`settings_on_mouse` 新增 case 7 事件处理：保存时调 `sandbox_policy_save`，校验失败弹出 `gui_dialog_alert` 显示原因
- [ ] 验收：管理员可编辑策略并保存；非管理员保存被拒；非法策略提示原因（spec 5.5.3）

---

## 13. 编写单元测试

**写作指导**：覆盖核心业务逻辑的正确性与边界。依据 design 2.7.1/2.7.2。

### 13.1 危害判定单元测试
- [ ] 编写测试：构造事件流（含黑名单/白名单/规则命中/多评级冲突），断言 `sandbox_judge` 输出 verdict 与 risk_level
- [ ] 覆盖用例：TC-12 白黑名单互斥校验、规则集空降级、多评级取最高
- [ ] 验收：所有断言通过

### 13.2 策略校验单元测试
- [ ] 编写测试：构造非法策略（阈值 0/负/超上限、白黑名单冲突），断言 `sandbox_policy_validate` 返回 0 + 正确原因
- [ ] 验收：合法策略返回 1；各非法场景返回 0 + 原因

### 13.3 信任列表单元测试
- [ ] 编写测试：构造 128 条信任列表，断言 `sandbox_trust_match` 命中/未命中；测量 128 条匹配耗时 < 100ms
- [ ] 覆盖用例：重复 add 幂等、普通用户 add 拒绝、管理员 add/remove 成功
- [ ] 验收：匹配正确 + 性能达标（spec 4.1.2）

### 13.4 审计日志单元测试
- [ ] 编写测试：写入 256+1 条事件，断言环形缓冲覆盖最旧；按时间/操作者/软件/类型多维检索断言匹配子集
- [ ] 覆盖用例：审计不可篡改（无 update/delete 接口）、先写后执行契约
- [ ] 验收：追加写入正确、检索匹配正确、无篡改接口

---

## 14. 编写集成测试

**写作指导**：跨模块协作与状态机全分支覆盖。依据 design 2.7.2 TC-01~TC-11。

### 14.1 准入决策全流程集成测试
- [ ] TC-01 信任列表免测：软件在信任列表→admit 返回 ALLOW/reason=TRUSTED，不启动测试
- [ ] TC-02 无害自动信任：测试无害→自动加入信任列表 + 审计 + ALLOW
- [ ] TC-03 有害拒绝：测试有害→DENY，不自动安装
- [ ] TC-08 沙盒不可用降级：is_available=0→degraded 放行 + 告警审计
- [ ] TC-13 策略变更不影响进行中测试：测试中变更策略→当前测试沿用旧策略
- [ ] TC-14 规则集降级：规则文件损坏→内置最小规则集 + 告警
- [ ] 验收：全状态机分支决策结果符合预期

### 14.2 VM 沙盒执行集成测试
- [ ] TC-09 测试超时：构造 JMP 0 无限循环字节码→60 秒强制终止→verdict=TIMEOUT
- [ ] TC-10 资源超限：构造高频指令字节码→超 CPU 阈值→限制 + RESOURCE_EXCEED 事件
- [ ] TC-11 沙盒重置：测试后检查工作目录已删除、VM 状态已重置
- [ ] 验收：超时/超限/重置行为符合 spec 5.1 规则

### 14.3 绕过批准集成测试
- [ ] TC-04 管理员绕过有害：有害 + 管理员密码正确→审计成功→ALLOW
- [ ] TC-05 普通用户绕过拒绝：普通用户→返回 0 + 权限不足
- [ ] TC-06 绕过密码错误：管理员密码错误→返回 0 + 失败审计
- [ ] TC-07 审计失败阻断绕过：模拟审计写入失败→返回 0 + 阻断安装
- [ ] 验收：权限/密码/审计前置全分支符合 spec 5.3

---

## 15. 编写端到端与回归测试

**写作指导**：真实安装路径与向后兼容验证。依据 design 2.7.2 TC-15 与 2.7.3。

### 15.1 端到端安装流程测试
- [ ] 触发 `updater_install` 安装无害软件包，断言准入决策介入并最终安装成功
- [ ] 触发安装有害软件包，断言被拒绝（无绕过）或经管理员绕过后安装
- [ ] 验收：安装流程与沙盒准入端到端联动正确

### 15.2 向后兼容回归测试
- [ ] 以 `FSOS_SANDBOX_ENABLED=0` 构建，运行 `python first/tools/fsos.py verify --timeout 25 --no-gdb`，断言全部既有功能不破坏
- [ ] 以 `FSOS_SANDBOX_ENABLED=1`（默认）构建，运行同样验证，断言既有功能 + 沙盒新功能均正常
- [ ] 验收：宏开关两种模式下验证均通过（spec 4.5.1/4.5.6 兼容性）

---

## 16. 构建与整体验证

**写作指导**：确保整体可构建、可验证、不破坏现有功能。依据 design 2.7.3。

### 16.1 增量构建验证
- [ ] 每完成一个 P 级别（P0 基础/P0 编排/P1 管理/P2 表现），运行 `python first/tools/fsos.py build` 确保编译通过
- [ ] 编译错误时优先修复，不累积技术债
- [ ] 验收：每阶段构建产物生成成功

### 16.2 整体验证
- [ ] 全部模块完成后运行 `python first/tools/fsos.py build` 完整构建
- [ ] 运行 `python first/tools/fsos.py verify --timeout 25 --no-gdb` 整体验证
- [ ] 验收：构建 + 验证均通过，无新增警告/错误

### 16.3 沙盒开关切换验证
- [ ] 切换 `FSOS_SANDBOX_ENABLED=OFF` 构建验证，确认降级路径正确（直接安装 + 告警）
- [ ] 切换回 `ON` 构建验证，确认沙盒功能完整启用
- [ ] 验收：两种开关状态下系统均可用且行为符合预期

---

## 17. 代码审查与最终确认

**写作指导**：最终质量保障，确保设计与实现一致、变更范围可控。

### 17.1 关键代码审查
- [ ] 审查 `sandbox_core.c` 状态机全分支与 design 2.1.3.1 一致
- [ ] 审查 `sandbox_bypass.c` 审计前置顺序（先 write 后放行）不可颠倒
- [ ] 审查 `vm.c` 重构后 `vm_run` 旧接口语义完全不变
- [ ] 审查 `updater.c` 准入插入受宏控制且降级路径正确
- [ ] 验收：审查意见全部 resolved

### 17.2 设计与实现一致性核对
- [ ] 核对所有 design 2.2.2.x 接口签名与实现一致
- [ ] 核对 design 2.8.1 新增文件清单全部创建、2.8.2 改动文件清单全部修改
- [ ] 核对 spec 5.x 所有业务规则在任务中均有覆盖
- [ ] 验收：设计文档与代码实现一一对应，无遗漏

### 17.3 变更范围最终确认
- [ ] 通过 `git diff --stat` 确认变更文件范围与 design 2.8 一致（无意外改动既有文件）
- [ ] 确认 `installer.c`/`uninstaller.c`/`permission.h` 等不应改动文件保持原样
- [ ] 验收：变更范围可控，无越界修改

---

> **任务统计**：共 17 个主任务，62 个子任务，覆盖 spec 全部 6 大核心能力 + design 全部 7 模块 + 4 集成点 + 3 层测试。
> **依赖关系**：1→2→3→4→5→6→7→8→9→10→11→12（主线串行）；13/14/15 依赖 1-12；16 依赖 13-15；17 依赖 16。
> **构建命令**：`python first/tools/fsos.py build` ｜ **验证命令**：`python first/tools/fsos.py verify --timeout 25 --no-gdb`
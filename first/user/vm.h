// vm.h - 简易栈式字节码虚拟机 (演示/教学用途)
//
// 提供栈式字节码执行器, 可在终端用 'vm' 命令运行内置演示程序。
//
// 重要 (安全边界说明): 本 VM **不是**安全隔离环境。它只是一个 17 条操作码的玩具
// 解释器, 既不执行 x86-64 原生代码, 也没有任何 syscall/文件系统拦截能力, 因此
// 不能被当作"不受信任软件的沙盒"使用; sandbox_runner 也不再用它冒充运行时测试。
#ifndef VM_H
#define VM_H

#include <stdint.h>
#include "sandbox.h"

// VM 执行结果
#define VM_OK     0
#define VM_HALT   1
#define VM_ERROR  (-1)

// 运行一段字节码 (返回 VM_OK/VM_HALT/VM_ERROR)
int vm_run(const uint8_t* code, int len);

// VM 执行扩展 (不改动原 vm_run): 额外挂资源限制与行为事件回调
// policy: 资源限制 (可为 NULL = 不限制); event_cb: 事件回调 (可为 NULL)
int vm_run_sandbox(const uint8_t* code, int len,
                   const sandbox_policy_t* policy,
                   void (*event_cb)(sandbox_event_type_t type,
                                    const char* detail,
                                    uint32_t resource_value));

// 终端命令入口: vm
void vm_command(char* args);

#endif // VM_H

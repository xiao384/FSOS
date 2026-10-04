// sandbox_runner.h - 沙盒测试执行模块
#ifndef SANDBOX_RUNNER_H
#define SANDBOX_RUNNER_H

#include "sandbox.h"
#include "sandbox_policy.h"

// 沙盒测试执行: 对被测软件包做**静态检查**并生成报告。
//
// 重要 (诚实性契约): FSOS 没有可执行不受信任原生代码的隔离环境, 因此本函数
// 绝不做运行时行为采集, 也绝不宣称"测试通过":
//   * 报告 complete 恒为 0;
//   * 报告 verdict 恒为 SANDBOX_VERDICT_INCOMPLETE (除非事件缓冲溢出, 同样是 INCOMPLETE);
//   * 报告 events 是静态发现 (路径/标识 + 包文件内命中的危险特征串), 供 sandbox_judge
//     做风险评级、供 sandbox_admit 决定"拒绝 / 待用户确认"。
// 真正的运行时测试要等隔离执行环境落地后在此补上, 届时才允许出现 HARMLESS。
//
// 前置条件: 内核已完成 vfs_init() (读取包文件走 VFS)。
// 返回: 1=报告已生成(见 report_out->verdict), 0=入参非法
int sandbox_test_run(const sandbox_package_t* pkg,
                     const sandbox_policy_t* policy,
                     sandbox_test_report_t* report_out);

// 沙盒环境重置: 清除事件流 (静态检查无文件系统副作用)
int sandbox_reset(void);

#endif // SANDBOX_RUNNER_H

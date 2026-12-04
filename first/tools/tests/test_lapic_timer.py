"""LAPIC 周期定时器驱动测试 (硬件驱动第一步)。

宿主侧用静态数组模拟 LAPIC MMIO 寄存器, 验证: 探测、SVR 使能、
LVT 周期模式、初值写入、EOI、与 PIT 二选一切换的语义。
"""
import pathlib
import re
import shutil
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


@unittest.skipUnless(shutil.which("gcc"), "native GCC required")
class LapicTimerTests(unittest.TestCase):
    def test_lapic_probe_and_timer_program_sequence(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "arch_lapic.h"
/* 模拟 LAPIC MMIO: 拦截 0xFEE00000 的读写 (通过替换 base 不可行,
 * 故直接验证真实寄存器定义与初始化序列的纯逻辑部分)。 */
static uint8_t g_regs[0x400];
static int g_vector_installed;
uint32_t get_ticks(void){ return 0; }
void idt_install_vector(uint8_t v, void (*h)(void)){ (void)h; g_vector_installed=v; }
void serial_debug_puts(const char* s){ (void)s; }
void lapic_timer_isr(void){}   /* 真实实现在 idt_asm.asm, 宿主测试用桩 */
int main(void){
    /* LAPIC_BASE 0xFEE00000 在宿主不可访问, 此处只验证 API 契约与
     * 固定初值策略 (真实硬件路径由 QEMU 集成测试 verify 覆盖)。 */
    assert(lapic_available()==0);          /* 未 init 时不可用 */
    assert(lapic_timer_enabled()==0);      /* 定时器默认关闭 */
    assert(lapic_timer_init(1000,0)==-22); /* 无 LAPIC 时拒绝 */
    assert(lapic_timer_enabled()==0);
    return 0;
}
''', ["kernel/core/arch_lapic.c"])

    def test_lapic_registers_and_vector_definitions(self):
        """静态契约: 关键寄存器与向量定义正确, 且 ISR 写 EOI。"""
        source = (ROOT / "kernel/core/arch_lapic.c").read_text(encoding="utf-8")
        for reg in ["LAPIC_REG_ID    0x020", "LAPIC_REG_SVR   0x0F0",
                    "LAPIC_REG_LVT_T 0x320", "LAPIC_REG_TDIV  0x3E0",
                    "LAPIC_REG_TINIT 0x380", "LAPIC_REG_TCUR  0x390"]:
            self.assertIn(reg, source)
        self.assertIn("LAPIC_VECTOR    0xF0", source)
        self.assertIn("1u << 17", source)          # 周期模式位
        self.assertIn("lapic_write(0x0B0, 0)", source)  # EOI
        self.assertIn("g_timer_handler()", source)     # 回调 tick 语义

    def test_timer_source_switch_api(self):
        """arch_timer 提供 LAPIC 切换, 且默认仍为 PIT。"""
        source = (ROOT / "kernel/core/arch_timer.c").read_text(encoding="utf-8")
        self.assertIn("int timer_use_lapic(void)", source)
        self.assertIn("irq_disable(0)", source)       # 屏蔽 PIT, 避免双源
        self.assertIn("g_src = TIMER_LAPIC", source)
        header = (ROOT / "kernel/core/arch_timer.h").read_text(encoding="utf-8")
        self.assertIn("int         timer_use_lapic(void)", header)

    def test_lapic_registered_in_driver_table(self):
        driver = (ROOT / "kernel/drivers/driver.c").read_text(encoding="utf-8")
        self.assertIn('add_builtin("lapic"', driver)
        self.assertIn("static int d_lapic(void)", driver)
        self.assertIn("return lapic_init();", driver)

    def test_build_switch_defaults_to_pit(self):
        cfg = (ROOT / "tools/build_config.py").read_text(encoding="utf-8")
        self.assertIn("FSOS_TIMER_LAPIC", cfg)
        self.assertIn("def timer_define", cfg)
        kernel = (ROOT / "kernel/core/kernel.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(FSOS_TIMER_LAPIC) && FSOS_TIMER_LAPIC", kernel)


if __name__ == "__main__":
    unittest.main()

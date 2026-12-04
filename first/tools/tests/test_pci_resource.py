#!/usr/bin/env python3
"""test_pci_resource.py - K2-T7 PCI 资源冲突表契约。"""
import unittest

from test_gui_framework import run_c

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include "kernel/drivers/drv_pci_resource.c"
'''


class PciResourceTests(unittest.TestCase):

    def check(self, body):
        run_c(HARNESS + "\nint main(void){\n" + body + "\nreturn 0;}\n", [])

    def test_mmio_overlap_rejected(self):
        self.check(r'''
assert(pci_res_reserve(0x100000, 0x1000, 0, 0, 1, 0, PCI_RES_MMIO) == 0);
assert(pci_res_reserve(0x101000, 0x1000, 0, 0, 2, 0, PCI_RES_MMIO) == 0);
assert(pci_res_reserve(0x100800, 0x1000, 0, 0, 3, 0, PCI_RES_MMIO) == -16);
assert(pci_res_count() == 2);
''')

    def test_irq_conflict(self):
        self.check(r'''
assert(pci_res_reserve(1, 1, 11, 0, 1, 0, PCI_RES_IRQ) == 0);
assert(pci_res_reserve(2, 1, 11, 0, 2, 0, PCI_RES_IRQ) == -16);
assert(pci_res_reserve(3, 1, 12, 0, 3, 0, PCI_RES_IRQ) == 0);
''')

    def test_invalid_and_full(self):
        self.check(r'''
assert(pci_res_reserve(0, 0, 0, 0, 0, 0, PCI_RES_MMIO) == -22);
assert(pci_res_reserve(0, 0, 0, 0, 0, 0, PCI_RES_IRQ) == -22);
for (int i = 0; i < 32; i++)
    assert(pci_res_reserve((uint64_t)0x100000 + (uint64_t)i * 0x2000u, 0x1000,
                           0, 0, (uint8_t)i, 0, PCI_RES_MMIO) == 0);
assert(pci_res_reserve(0x900000, 0x1000, 0, 0, 33, 0, PCI_RES_MMIO) == -28);
''')

    def test_pci_enable_wiring(self):
        import pathlib
        root = pathlib.Path(__file__).resolve().parents[2]
        text = (root / "kernel/drivers/pci.c").read_text(encoding="utf-8")
        self.assertIn("pci_res_reserve", text)
        self.assertIn("return -16", text)


if __name__ == "__main__":
    unittest.main()
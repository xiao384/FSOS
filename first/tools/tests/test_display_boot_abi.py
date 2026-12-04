#!/usr/bin/env python3
"""test_display_boot_abi.py - disp_boot_t ABI 与地址边界 (P0.5)

约束引导器 (loader.asm / uefi main.c) 与内核 (gfx.h/gfx.c) 共用的
16 字节低内存状态块: 布局、枚举值、地址不重叠。
"""
import pathlib
import re
import unittest

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
GFX_H = (ROOT / "kernel/drivers/gfx.h").read_text(encoding="utf-8")
EFI_H = (ROOT / "boot/uefi/efi.h").read_text(encoding="utf-8")

ABI_BODY = r'''
#include <assert.h>
#include <stddef.h>

int main(void) {
    assert(sizeof(disp_boot_t) == 16);
    assert(offsetof(disp_boot_t, magic) == 0);
    assert(offsetof(disp_boot_t, req_w) == 4);
    assert(offsetof(disp_boot_t, req_h) == 6);
    assert(offsetof(disp_boot_t, src) == 8);
    assert(offsetof(disp_boot_t, reason) == 9);
    assert(offsetof(disp_boot_t, reserved) == 10);

    assert(DISP_BOOT_MAGIC == 0x42505344UL);
    assert(DISP_BOOT_ADDR == 0x66C0UL);
    assert(DISP_BOOT_ADDR + sizeof(disp_boot_t) <= 0x6800UL);
    assert(DISP_BOOT_ADDR > GFX_MODE_COUNT_ADDR + 1UL);
    assert(DISP_BOOT_ADDR >= GFX_MODE_TABLE_ADDR + GFX_MODE_MAX * sizeof(gfx_mode_t));

    assert(GFX_PATH_MODE13H == 0 && GFX_PATH_VBE == 1 && GFX_PATH_GOP == 2);
    assert(GFX_SRC_DEFAULT == 0 && GFX_SRC_SAVED == 1 && GFX_SRC_SHIFT == 2);
    assert(GFX_REASON_OK == 0 && GFX_REASON_NOT_PROVIDED == 1);
    assert(GFX_REASON_NO_CANDIDATES == 2 && GFX_REASON_NO_CANDIDATES_BIOS == 3);
    return 0;
}
'''


class DisplayBootAbiTests(unittest.TestCase):

    def test_disp_boot_layout_16_bytes(self):
        run_c(ABI_BODY, [])
        self.assertIn('typedef struct {\n    uint32_t magic;\n    uint16_t req_w;',
                      GFX_H)
        self.assertIn('_Static_assert(sizeof(disp_boot_t) == 16', EFI_H)

    def test_addresses_do_not_overlap_mode_table_or_acpi(self):
        self.assertIn("#define DISP_BOOT_ADDR   0x66C0UL", GFX_H)
        self.assertIn("#define DISP_BOOT_ADDR  0x66C0UL", EFI_H)
        self.assertIn("#define ACPI_RSDP_COPY_ADDR 0x6800UL", EFI_H)
        start = 0x66C0
        self.assertLessEqual(start + 16, 0x6800)
        self.assertNotIn(start, range(0x6500, 0x6602))
        self.assertNotIn(start + 15, range(0x6500, 0x6602))
        # 内核侧不得再出现旧的 0x66C0 冲突写入点
        gfx_c = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")
        self.assertIn("DISP_BOOT_ADDR", gfx_c)
        self.assertNotIn("0x6800", gfx_c)
        self.assertNotIn("0x6500UL", gfx_c)

    def test_enums_match_contract(self):
        for name, value in (("GFX_PATH_MODE13H", 0), ("GFX_PATH_VBE", 1),
                            ("GFX_PATH_GOP", 2), ("GFX_SRC_DEFAULT", 0),
                            ("GFX_SRC_SAVED", 1), ("GFX_SRC_SHIFT", 2),
                            ("GFX_REASON_OK", 0), ("GFX_REASON_NOT_PROVIDED", 1),
                            ("GFX_REASON_NO_CANDIDATES", 2),
                            ("GFX_REASON_NO_CANDIDATES_BIOS", 3)):
            self.assertRegex(GFX_H, rf"{name}\s*=\s*{value}\b")

    def test_efi_side_writes_16_byte_block(self):
        main_c = (ROOT / "boot/uefi/main.c").read_text(encoding="utf-8")
        self.assertRegex(main_c, r"DISP_BOOT_ADDR")
        self.assertRegex(main_c, r"db->magic\s*=\s*DISP_BOOT_MAGIC")
        self.assertRegex(main_c, r"db->req_w\s*=\s*1920")
        self.assertRegex(main_c, r"db->req_h\s*=\s*1080")
        self.assertRegex(main_c, r"db->reason\s*=")

    def test_bios_loader_writes_src_and_reason(self):
        loader = (ROOT / "boot/loader.asm").read_text(encoding="utf-8")
        self.assertIn("0x66C0", loader)
        self.assertIn("mov byte [0x66C8], 2", loader)   # Shift -> src
        self.assertIn("mov byte [0x66C8], 1", loader)   # saved -> src
        self.assertIn("mov byte [0x66C9], 3", loader)   # BIOS no candidates

    def test_uefi_publish_matches_kernel_layout(self):
        self.assertIn("#define GFX_MODE_TABLE_ADDR 0x6500UL", EFI_H)
        self.assertIn("#define GFX_MODE_COUNT_ADDR 0x6600UL", EFI_H)
        self.assertIn("#define GFX_MODE_MAX        32", EFI_H)
        self.assertIn("_Static_assert(sizeof(gfx_mode_t) == 8", EFI_H)
        for offset in (2, 4, 6):
            self.assertRegex(EFI_H, rf"offsetof\(gfx_mode_t, \w+\) == {offset}")
        self.assertIn("typedef struct {\n    uint16_t mode_id;\n    uint16_t width;\n"
                      "    uint16_t height;\n    uint8_t  bpp;", GFX_H)

    def test_candidate_cap_is_32(self):
        main_c = (ROOT / "boot/uefi/main.c").read_text(encoding="utf-8")
        self.assertIn("candCount<GFX_MODE_MAX", main_c)
        self.assertIn("(uint16_t)candCount", main_c)
        self.assertIn("[UEFI] GOP mode candidates=", main_c)
        # SetMode 必须发生在候选发布之后
        self.assertLess(main_c.index("GFX_MODE_COUNT_ADDR"),
                        main_c.index("gop->SetMode"))

    def test_uefi_does_not_touch_acpi_addr(self):
        main_c = (ROOT / "boot/uefi/main.c").read_text(encoding="utf-8")
        code = "\n".join(line.split("//")[0] for line in main_c.splitlines())
        self.assertNotIn("0x6800", code)
        self.assertNotIn("0x6400", code)
        self.assertIn("ACPI_RSDP_COPY_ADDR", code)


if __name__ == "__main__":
    unittest.main()
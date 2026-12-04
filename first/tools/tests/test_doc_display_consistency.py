#!/usr/bin/env python3
"""test_doc_display_consistency.py - README 默认路径与 CLI 一致性 (P0.7 / G-D5)"""
import contextlib
import io
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
README = (ROOT / "tools/README_VMWARE.md").read_text(encoding="utf-8")

sys.path.insert(0, str(ROOT / "tools"))
import connectivity_vm as vm


def prepare_help():
    buffer = io.StringIO()
    with contextlib.redirect_stdout(buffer):
        with contextlib.suppress(SystemExit):
            vm.parser().parse_args(["prepare", "--help"])
    return buffer.getvalue()


class DocDisplayConsistencyTests(unittest.TestCase):

    def test_readme_has_default_uefi_section(self):
        self.assertIn("默认产物 = UEFI", README)
        self.assertIn("1920×1080", README)
        self.assertIn("firmware = \"efi\"", README.replace("`", ""))
        self.assertIn("svga.vramSize = 33554432", README.replace("`", ""))
        self.assertIn("[connectivity] firmware=efi display=GOP target=1920x1080",
                      README)
        self.assertIn("python first/tools/connectivity_vm.py prepare", README)
        self.assertIn("build/connectivity-vmware/FSOS-connectivity.vmx", README)

    def test_readme_bios_section_states_limit(self):
        self.assertIn("--firmware bios", README)
        self.assertIn("BIOS 兼容路径", README)
        self.assertIn("不承诺 1920×1080", README)
        self.assertIn("VBE 模式列表", README)

    def test_readme_commands_exist_in_help(self):
        help_text = prepare_help()
        documented = set(re.findall(r"--[a-z][a-z0-9-]*", README))
        # README 里出现的 prepare 参数必须真实存在 (排除其他子命令/历史参数)
        for option in sorted(documented):
            if option in ("--firmware", "--target-resolution", "--no-auto-pack",
                          "--artifact-dir", "--out", "--replace", "--bluetooth-windows"):
                self.assertIn(option, help_text, f"README documents unknown option {option}")
        self.assertIn("uefi", help_text)
        self.assertIn("bios", help_text)

    def test_default_section_precedes_bios_section(self):
        self.assertLess(README.index("默认产物 = UEFI"), README.index("BIOS 兼容路径"))
        self.assertNotIn("## 原有 UEFI 验收包", README)

    def test_help_lists_both_firmware_paths(self):
        help_text = prepare_help().lower()
        self.assertIn("uefi", help_text)
        self.assertIn("bios", help_text)
        self.assertIn("1920x1080", help_text)
        self.assertIn("guaranteed", help_text)

    def test_summary_contains_three_fields(self):
        report = {"vram": 33554432, "verdict": "PASS"}
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            vm._print_summary("uefi", (1920, 1080), report)
        line = buffer.getvalue()
        for field in ("firmware=efi", "display=GOP", "target=1920x1080",
                      "vram=33554432", "check=PASS"):
            self.assertIn(field, line)
        self.assertIn("highest=", line)

    def test_bios_summary_states_limit(self):
        report = {"vram": None, "verdict": "PASS"}
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            vm._print_summary("bios", (1920, 1080), report)
        line = buffer.getvalue()
        self.assertIn("display=VBE", line)
        self.assertIn("not guaranteed 1920x1080", line)

    def test_readme_commands_subset_of_help(self):
        sys.path.insert(0, str(ROOT / "tools"))
        import verify_display_overhaul
        self.assertEqual(verify_display_overhaul.docs_only(), 0)


if __name__ == "__main__":
    unittest.main()
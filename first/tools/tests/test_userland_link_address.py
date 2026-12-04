"""A flat ELF wrapper must preserve the non-PIC program's linked addresses."""
import contextlib
import io
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_userland as build
from host_platform import detect, new


class UserlandLinkAddressTests(unittest.TestCase):
    def test_platform_link_addresses_and_unsupported_format(self):
        with tempfile.TemporaryDirectory() as td:
            script = Path(td) / "with spaces.ld"
            pe = build.user_link_options(SimpleNamespace(ld_emu="i386pep"), str(script))
            self.assertIn("-Wl,--image-base,0x2001f000", pe)
            self.assertIn("-Wl,--section-alignment,0x1000", pe)
            self.assertFalse(script.exists())
            elf = build.user_link_options(SimpleNamespace(ld_emu="elf_x86_64"), str(script))
            self.assertIn("-Wl,-T," + str(script), elf)
            self.assertIn(". = 0x20020000;", script.read_text())
            self.assertIn("*(.bss .bss.*)", script.read_text())
            with self.assertRaises(SystemExit):
                build.user_link_options(SimpleNamespace(ld_emu="i386pe"), str(script))

    def test_allocated_sections_ignore_debug_and_reject_different_lma(self):
        sections = """
Idx Name          Size      VMA               LMA               File off  Algn
  0 .text         00000010  0000000020020000  0000000020020000  00000600  2**4
                  CONTENTS, ALLOC, LOAD, READONLY, CODE
  1 .bss          00000020  0000000020020020  0000000020020020  00000000  2**4
                  ALLOC
  2 .debug_info   00000080  0000000000000000  0000000000000000  00000800  2**0
                  CONTENTS, READONLY, DEBUGGING
"""
        with patch.object(build.subprocess, "run", return_value=SimpleNamespace(stdout=sections)):
            self.assertEqual(build.parse_sections("objdump", "fixture"),
                             [(build.USER_CODE_BASE, 16, False),
                              (build.USER_CODE_BASE + 32, 32, True)])
        bad = sections.replace("0000000020020000  00000600", "0000000000100000  00000600")
        with patch.object(build.subprocess, "run", return_value=SimpleNamespace(stdout=bad)):
            with self.assertRaisesRegex(SystemExit, "VMA/LMA"):
                build.parse_sections("objdump", "fixture")

    def test_packager_refuses_old_link_base_missing_entry_and_bss_entry(self):
        base = build.USER_CODE_BASE
        self.assertEqual(build.linked_layout({"_start": base + 3}, [(base, 64, False)], 32),
                         (base, 64, 3, 0))
        with self.assertRaisesRegex(SystemExit, "differs from runtime"):
            build.linked_layout({"_start": 0x140001000}, [(0x140001000, 64, False)], 32)
        with self.assertRaises(SystemExit):
            build.linked_layout({}, [(base, 64, False)], 32)
        with self.assertRaisesRegex(SystemExit, "outside loaded"):
            build.linked_layout({"_start": base + 63}, [(base, 64, False)], 32)
        with self.assertRaisesRegex(SystemExit, "Invalid section span"):
            build.linked_layout({"_start": base}, [(base, 16, False)], 32)

    @unittest.skipUnless(all(shutil.which(t) for t in ("gcc", "objcopy", "nm", "objdump")),
                         "GNU C/binutils required")
    def test_real_nonpic_string_and_function_pointers_match_packaged_addresses(self):
        facts = detect()
        inject = new(facts)
        gcc = build.find_tool("gcc", facts, "cc")
        target = subprocess.run([gcc, "-dumpmachine"], capture_output=True, text=True, check=True).stdout
        if not any(name in target.lower() for name in ("mingw", "linux", "elf", "freebsd")):
            self.skipTest("Compatible GNU PE/ELF linker needed")
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "fixture.c").write_text(r'''
const char fixture_text[] = "FSOS fixed title";
const char* volatile fixture_pointer = fixture_text;
volatile unsigned fixture_bss[16];
void _start(void) { fixture_bss[0] = (unsigned)fixture_pointer[0]; }
void (* volatile fixture_callback)(void) = _start;
''')
            tools = [build.find_tool(t, facts) for t in ("objcopy", "nm", "objdump")]
            with patch.object(build, "ROOT", str(root)), patch.object(build, "USERLAND", str(root)), patch.object(build, "BUILD", str(root)), \
                    patch.object(build, "HEADER_DIR", str(root)), contextlib.redirect_stdout(io.StringIO()):
                build.build_program(gcc, *tools, "fixture", [], inject)
            syms = build.parse_nm(tools[1], str(root / "fixture.exe"))
            image = (root / "fixture.bin").read_bytes()
            elf = (root / "fixture.elf").read_bytes()
            base = build.USER_CODE_BASE
            text_address = syms["fixture_text"]
            ptr_offset = syms["fixture_pointer"] - base
            callback_offset = syms["fixture_callback"] - base
            self.assertEqual(struct.unpack_from("<Q", image, ptr_offset)[0], text_address)
            self.assertEqual(struct.unpack_from("<Q", image, callback_offset)[0], syms["_start"])
            self.assertEqual(image[text_address - base:text_address - base + 17], b"FSOS fixed title\0")
            # 多段封装: ELF 头 64 + 2*56 = 176 后才是扁平镜像; 首段 RX(5)
            phdr = struct.unpack_from("<II6Q", elf, 64)
            self.assertEqual(phdr[2:5], (build.ELF_HDR_TOTAL, base, base))
            self.assertEqual(phdr[1], 5)   # RX 段
            self.assertEqual(struct.unpack_from("<Q", elf, 24)[0], syms["_start"])
            self.assertEqual(elf[build.ELF_HDR_TOTAL:], image)
            # 第二个程序头 RW(6)
            phdr2 = struct.unpack_from("<II6Q", elf, 64 + 56)
            self.assertEqual(phdr2[1], 6)
            self.assertGreaterEqual(phdr2[6] + phdr2[3] - base, syms["fixture_bss"] + 64 - base)


if __name__ == "__main__":
    unittest.main()

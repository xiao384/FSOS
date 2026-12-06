"""原生 ELF 多段封装测试 (P1: W^X 前置)。

验证 build_userland.py 的 make_elf/linked_layout 生成 RX(5)+RW(6) 双段,
且各段页对齐、vaddr/offset 一致 —— 这是内核 elf_load 按段设置 NX 的前提。
"""
import pathlib
import struct
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


class UserlandElfSegmentsTests(unittest.TestCase):
    def _phdrs(self, elf: bytes):
        phnum = struct.unpack_from("<H", elf, 56)[0]
        phentsize = struct.unpack_from("<H", elf, 54)[0]
        phoff = struct.unpack_from("<Q", elf, 32)[0]
        out = []
        for i in range(phnum):
            off = phoff + i * phentsize
            typ, flags, poff, vaddr, paddr, filesz, memsz, align = struct.unpack_from(
                "<IIQQQQQQ", elf, off)
            out.append((typ, flags, poff, vaddr, filesz, memsz, align))
        return out

    def test_built_elfs_have_rx_rw_segments(self):
        """三个内嵌程序都由最新构建生成双段; 代码 RX, 数据 RW。"""
        for program in ("hello_c", "gui_demo", "terminal"):
            path = ROOT / "kernel/core" / f"{program}_elf.h"
            text = path.read_text(encoding="utf-8", errors="replace")
            # 内嵌头是字节数组, 用正则精确提取 0xNN 形式的字节重建 ELF
            import re
            hexbytes = [int(h, 16) for h in re.findall(r"0x([0-9A-Fa-f]{2})\b", text)]
            elf = bytes(hexbytes)
            self.assertGreater(len(elf), 64 + 2 * 56)
            phdrs = self._phdrs(elf)
            self.assertEqual(len(phdrs), 2, f"{program} 应有 2 个 PT_LOAD")
            rx, rw = phdrs
            self.assertEqual(rx[0], 1)      # PT_LOAD
            self.assertEqual(rx[1], 5)      # R|X
            self.assertEqual(rw[0], 1)
            self.assertEqual(rw[1], 6)      # R|W
            self.assertEqual(rx[3] & 0xFFF, 0)
            self.assertEqual(rw[3] & 0xFFF, 0)
            self.assertLess(rx[3], rw[3])

    def test_make_elf_generates_two_segments(self):
        """直接调用 make_elf 验证双段封装逻辑。"""
        import sys
        sys.path.insert(0, str(ROOT / "tools"))
        import build_userland as bu
        image = bytes(range(256)) * 32      # 8192 字节
        elf = bu.make_elf(image, entry_off=0, span=0x2000, split=0x1000)
        phdrs = self._phdrs(elf)
        self.assertEqual(len(phdrs), 2)
        self.assertEqual(phdrs[0][1], 5)
        self.assertEqual(phdrs[0][4], 0x1000)   # RX filesz
        self.assertEqual(phdrs[0][5], 0x1000)
        self.assertEqual(phdrs[1][1], 6)
        self.assertEqual(phdrs[1][3], bu.USER_CODE_BASE + 0x1000)
        # p_offset 跳过 ELF 头, 指向扁平镜像
        self.assertEqual(phdrs[0][2], bu.ELF_HDR_TOTAL)
        self.assertEqual(phdrs[1][2], bu.ELF_HDR_TOTAL + 0x1000)

    def test_make_elf_legacy_single_segment(self):
        """split=0 时退回单段 RWX (兼容旧镜像)。"""
        import sys
        sys.path.insert(0, str(ROOT / "tools"))
        import build_userland as bu
        elf = bu.make_elf(b"abc", entry_off=0, span=3, split=0)
        phdrs = self._phdrs(elf)
        self.assertEqual(len(phdrs), 1)
        self.assertEqual(phdrs[0][1], 7)

    def test_wx_enabled_in_kernel(self):
        """内核启动调用了 wx_init(1)。"""
        source = (ROOT / "kernel/core/kernel.c").read_text(encoding="utf-8")
        self.assertIn("wx_init(1)", source)

    def test_elf_loader_applies_nx_by_flags(self):
        """elf_load 按 p_flags 收敛权限: RX 段清 RW 保执行, RW 段 NX。"""
        source = (ROOT / "kernel/core/elf.c").read_text(encoding="utf-8")
        self.assertIn("paging_map_4k(v, pa, PG_USER | PG_RW | PG_NX | PG_OWNED)", source)
        self.assertIn("paging_set_4k_flags(v, flags)", source)
        self.assertNotIn("ro_pages[16]", source)


if __name__ == "__main__":
    unittest.main()

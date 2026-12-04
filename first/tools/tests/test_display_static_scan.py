#!/usr/bin/env python3
"""test_display_static_scan.py - 显示规则单一来源与安全路径静态扫描

防止同一阈值/文案在 settings.c、loader.asm 与 gfx.c 中出现两套口径。
"""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools"))
import verify_display_overhaul as vdo

ROOT = pathlib.Path(__file__).resolve().parents[2]
GFX_C = (ROOT / "kernel/drivers/gfx.c").read_text(encoding="utf-8")
GFX_H = (ROOT / "kernel/drivers/gfx.h").read_text(encoding="utf-8")
SETTINGS_C = (ROOT / "user/settings.c").read_text(encoding="utf-8")
LOADER = (ROOT / "boot/loader.asm").read_text(encoding="utf-8")


def extract(source, start_marker, end_marker=None):
    start = source.index(start_marker)
    if end_marker is None:
        opening = source.index("{", start)
        depth, end = 1, opening + 1
        while depth:
            depth += (source[end] == "{") - (source[end] == "}")
            end += 1
        return source[start:end]
    return source[start:source.index(end_marker, start)]


class DisplayStaticScanTests(unittest.TestCase):

    def test_recommend_single_source(self):
        self.assertIn("int gfx_mode_recommend(void)", GFX_C)
        self.assertIn("#define GFX_TARGET_W 1920", GFX_H)
        self.assertIn("#define GFX_TARGET_H 1080", GFX_H)
        # 业务层只调用 API, 不复制推荐阈值/规则
        self.assertNotIn("GFX_TARGET_W", SETTINGS_C)
        self.assertNotIn("GFX_TARGET_H", SETTINGS_C)
        self.assertNotIn("1920", SETTINGS_C)
        self.assertNotIn("1920", LOADER)

    def test_safe_path_has_no_hardcoded_pair(self):
        settings_safe = extract(SETTINGS_C, "static void display_safe(")
        self.assertNotIn("640", settings_safe)
        self.assertNotIn("480", settings_safe)
        self.assertIn("gfx_mode_pick_smallest", settings_safe)

        loader_safe = extract(LOADER, ".ldp_safe:", ".ldp_match:")
        loader_code = "\n".join(line.split(";")[0] for line in loader_safe.splitlines())
        self.assertNotIn("640", loader_code)
        self.assertNotIn("480", loader_code)
        self.assertIn("0x77FF", loader_safe)
        self.assertIn("mul", loader_safe)


    def test_threshold_scan_catches_fixture(self):
        hits = vdo.scan_static({"fixture": "if (w >= 1200) w = 600;"})
        self.assertEqual([h["rule"] for h in hits], ["threshold"])

    def test_hardcoded_pair_scan_catches_fixture(self):
        hits = vdo.scan_static({"fixture": "int a = 640, b = 480;"})
        self.assertEqual([h["rule"] for h in hits], ["hardcoded_pair"])

    def test_dual_axis_scan_catches_fixture(self):
        hits = vdo.scan_static({"fixture": "x = v * VGA_W / 320;"})
        self.assertEqual([h["rule"] for h in hits], ["dual_axis"])

    def test_stub_scan_catches_fixture(self):
        hits = vdo.scan_static({"fixture": "return 0; /* stub */"})
        self.assertEqual([h["rule"] for h in hits], ["stub"])


if __name__ == "__main__":
    unittest.main()
#!/usr/bin/env python3
"""test_perf_resolutions.py - 多分辨率性能采样 (P2.6 / FR-DISP-11)"""
import json
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import perf_baseline as pb


def make_runner(tmp, fail_1920=False):
    def runner(args):
        if "build" in args:
            return 1.0, 0, "=== PASS ==="
        resolution = "1920x1080" if "1920x1080" in args else "640x480"
        if resolution == "1920x1080" and fail_1920:
            return 2.0, 3, "FSOS_BOOT_OK"
        path = "GOP" if resolution == "1920x1080" else "VBE"
        serial = tmp / (resolution + ".log")
        serial.write_text(
            "FSOS_BOOT_OK\n"
            "[disp] path=%s req=%s act=%s src=default reason=ok cand=3 safe=0\n"
            "[perf] first_frame_ms=12\n[perf] flip_ms=3\n"
            % (path, resolution, resolution), encoding="utf-8")
        report = tmp / (resolution + "-display.json")
        report.write_text(json.dumps({"serial": str(serial)}), encoding="utf-8")
        return 2.0, 0, "FSOS_BOOT_OK\n[verify] display report: %s" % report
    return runner


class PerfResolutionsTests(unittest.TestCase):

    def test_default_two_resolutions(self):
        self.assertEqual(pb.DEFAULT_RESOLUTIONS, ("640x480", "1920x1080"))

    def test_failed_resolution_marks_not_ok(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = pb.sample(runner=make_runner(pathlib.Path(tmp), fail_1920=True))
        failed = data["resolutions"][1]
        self.assertFalse(failed["ok"])
        self.assertTrue(failed["error"])
        self.assertTrue(data["boot_ok"])
        self.assertFalse(all(e["ok"] for e in data["resolutions"]))

    def test_legacy_fields_kept(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = pb.sample(runner=make_runner(pathlib.Path(tmp)))
        for field in ("build_s", "build_ok", "verify_s", "boot_ok", "generated_at"):
            self.assertIn(field, data)
        self.assertTrue(data["build_ok"])
        self.assertTrue(data["boot_ok"])
        self.assertEqual(data["verify_s"], 2.0)

    def test_no_substitution_on_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            data = pb.sample(runner=make_runner(pathlib.Path(tmp), fail_1920=True))
        good, failed = data["resolutions"][0], data["resolutions"][1]
        self.assertEqual(good["path"], "VBE")
        self.assertIsNone(failed["path"])
        self.assertIsNone(failed["actual"])

    def test_parse_disp_missing_field_is_error(self):
        self.assertIsNone(pb.parse_disp(""))
        self.assertIsNone(pb.parse_disp("[disp] path=GOP"))
        parsed = pb.parse_disp(
            "[disp] path=GOP req=1920x1080 act=1920x1080 src=default "
            "reason=ok cand=3 safe=0")
        self.assertEqual(parsed, {"path": "GOP", "actual": "1920x1080"})


if __name__ == "__main__":
    unittest.main()
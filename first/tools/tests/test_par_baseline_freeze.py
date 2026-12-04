#!/usr/bin/env python3
"""test_par_baseline_freeze.py - M0-T1 基线冻结契约 (windows_ubuntu_parity)

不依赖冻结产物即可运行：校验字段契约、计数一致性、失败白名单与哈希工具，
避免“冻结前全量测试因缺文件而失败”的鸡生蛋问题。
"""
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import parity_baseline as pb

GATE_INFRA_FIELDS = {"commit", "timestamp", "host", "total", "pass", "fail", "skip"}


class ParityBaselineFreezeTests(unittest.TestCase):

    def test_schema_matches_gate_infra(self):
        self.assertTrue(GATE_INFRA_FIELDS <= set(pb.FIELDS),
                        "baseline-frozen must be a superset of gate baseline fields")
        for field in ("failed_cases", "duration_s", "build_ok", "boot_ok",
                      "toolchain", "worktree", "sha256"):
            self.assertIn(field, pb.FIELDS)

    def test_counts_consistent(self):
        self.assertTrue(pb.counts_consistent(
            {"total": 10, "pass": 7, "fail": 2, "skip": 1}))
        self.assertFalse(pb.counts_consistent(
            {"total": 10, "pass": 8, "fail": 2, "skip": 1}))

    def test_failed_cases_subset_of_known(self):
        self.assertTrue(pb.is_known_failure(
            "test_dock_update (test_dock_update.DockUpdateTests.test_x)"))
        self.assertFalse(pb.is_known_failure(
            "test_display_status (test_display_status.DisplayStatusTests.test_x)"))

    def test_frozen_file_has_hash(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "baseline-frozen.json"
            path.write_text('{"total": 1}\n', encoding="utf-8")
            digest = pb.write_sha256(path)
            self.assertEqual(digest, pb.sha256_file(path))
            record = (pathlib.Path(str(path) + ".sha256")).read_text(encoding="utf-8")
            self.assertIn(digest, record)
            self.assertIn("baseline-frozen.json", record)


if __name__ == "__main__":
    unittest.main()
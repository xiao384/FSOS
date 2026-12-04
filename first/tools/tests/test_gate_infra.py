"""S0.1/S0.3 门禁基础设施测试（基线 schema + fail-closed 判定）。"""
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]   # project root
sys.path.insert(0, str(ROOT / "first" / "tools"))

import fail_closed_scan as fcs

BASELINE = ROOT / "first" / "build" / "baseline.json"


class TestBaselineSchema(unittest.TestCase):

    def test_baseline_schema(self):
        self.assertTrue(BASELINE.is_file(), "baseline.json 不存在")
        d = json.loads(BASELINE.read_text(encoding="utf-8"))
        for k in ("commit", "timestamp", "host", "total", "pass", "fail",
                  "skip", "failed_cases", "duration_s", "build_ok", "boot_ok"):
            self.assertIn(k, d, "缺少字段 " + k)
        self.assertGreaterEqual(d["pass"], 844)
        self.assertLessEqual(d["skip"], 1)
        self.assertTrue(d["build_ok"] and d["boot_ok"])

    def test_baseline_counts_consistent(self):
        d = json.loads(BASELINE.read_text(encoding="utf-8"))
        self.assertEqual(d["pass"] + d["fail"] + d["skip"], d["total"])
        self.assertEqual(len(d["failed_cases"]), d["fail"])


class TestFailClosedScan(unittest.TestCase):

    def test_fail_closed_detects_stub(self):
        hits = fcs._check("1", 10, [(10, "return 0;")], "x.c")
        self.assertEqual(len(hits), 1)

    def test_fail_closed_ignores_real_impl(self):
        hits = fcs._check("1", 10, [(10, "vfs_write(a, b, c);"), (11, "return 0;")], "x.c")
        self.assertEqual(hits, [])

    def test_exempt_requires_registration(self):
        hits = fcs._check("1", 10, [(10, "return 0; /* @fail-closed-exempt: x */")], "x.c")
        self.assertEqual(hits, [])


if __name__ == "__main__":
    unittest.main()
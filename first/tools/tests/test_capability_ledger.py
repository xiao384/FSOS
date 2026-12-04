"""S0.2 能力台账校验测试。"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]   # project root
sys.path.insert(0, str(ROOT / "first" / "tools"))

import capability_ledger as cl


class TestCapabilityLedger(unittest.TestCase):

    def test_items_cover_62(self):
        ledger = cl.build_ledger()
        self.assertEqual(len(ledger["items"]), 62)
        self.assertEqual(cl.validate_ledger(ledger), [])

    def test_dependency_cycle_detected(self):
        ledger = cl.build_ledger()
        a, b = ledger["items"][0]["id"], ledger["items"][1]["id"]
        ledger["items"][0]["dependencies"] = [b]
        ledger["items"][1]["dependencies"] = [a]
        errs = cl.validate_ledger(ledger)
        self.assertTrue(any("cycle" in e for e in errs), errs)

    def test_evidence_requires_production_build(self):
        ledger = cl.build_ledger()
        ledger["items"][0]["evidence"] = [{"build_kind": "测试", "command": "x"}]
        errs = cl.validate_ledger(ledger)
        self.assertTrue(any("仅测试构建" in e for e in errs), errs)

    def test_bad_id_rejected(self):
        ledger = cl.build_ledger()
        ledger["items"][0]["id"] = "FR-BAD-99"
        errs = cl.validate_ledger(ledger)
        self.assertTrue(any("bad id" in e for e in errs), errs)


if __name__ == "__main__":
    unittest.main()
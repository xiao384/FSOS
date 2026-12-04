#!/usr/bin/env python3
"""test_par_decisions.py - M0-T2 用户拍板项与阻塞登记契约。"""
import json
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
DECISIONS = ROOT / "build" / "gates" / "M0" / "decisions.json"
BLOCKING = {"Q19", "Q20", "Q21", "Q22", "Q28"}
STATUSES = {"confirmed", "default", "blocked"}
STAGES = {"M0", "M1", "M2", "M3", "M4", "M5", "M6"}


class ParityDecisionsTests(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.data = json.loads(DECISIONS.read_text(encoding="utf-8"))
        cls.by_id = {entry["id"]: entry for entry in cls.data["decisions"]}

    def test_blocking_questions_present(self):
        for identifier in BLOCKING:
            self.assertIn(identifier, self.by_id, "missing blocking decision %s" % identifier)
        self.assertEqual(set(self.data["blocking_questions"]), BLOCKING)

    def test_default_marked_not_confirmed(self):
        for entry in self.data["decisions"]:
            self.assertIn(entry["status"], STATUSES)
            if entry["status"] == "default":
                self.assertNotIn("用户确认", entry["accepted_by"])
                self.assertTrue(entry["default_assumption"])
                self.assertIn("默认", entry["accepted_by"])

    def test_blocked_stage_mapping(self):
        blocked = [entry for entry in self.data["decisions"] if entry["status"] == "blocked"]
        self.assertEqual(sorted(entry["id"] for entry in blocked),
                         sorted(self.data.get("blocked_stages", [])))
        for entry in blocked:
            self.assertIn(entry["blocks_stage"], STAGES)
        for entry in self.data["decisions"]:
            token = entry["blocks_stage"].split("/")[0].split("~")[0]
            self.assertTrue(token.startswith("M") or token == "门禁",
                            "bad blocks_stage: %s" % entry["blocks_stage"])


if __name__ == "__main__":
    unittest.main()
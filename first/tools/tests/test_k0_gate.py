#!/usr/bin/env python3
"""test_k0_gate.py - K0-T12 门禁工具结构、正例与负例。"""
import importlib.util
import json
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fsos = load("fsos_tool", TOOLS / "fsos.py")
verify_boot = load("verify_boot_tool", TOOLS / "verify_boot.py")

SELFTEST_OK = "\r\n".join(
    "[selftest] name=%s status=ok reason=ok" % name
    for name in verify_boot.SELFTEST_ORDER)


class SelftestAssertTests(unittest.TestCase):

    def test_fixed_order_accepted(self):
        result = verify_boot.judge_selftest(SELFTEST_OK, 7)
        self.assertTrue(result["ok"], result)
        self.assertEqual([item[0] for item in result["records"]],
                         list(verify_boot.SELFTEST_ORDER))

    def test_truncated_records_rejected(self):
        lines = SELFTEST_OK.split("\r\n")
        result = verify_boot.judge_selftest("\r\n".join(lines[:6]), 7)
        self.assertFalse(result["ok"])
        self.assertIn("need 7", result["error"])

    def test_reordered_records_rejected(self):
        lines = SELFTEST_OK.split("\r\n")
        reordered = [lines[1], lines[0]] + lines[2:]
        result = verify_boot.judge_selftest("\r\n".join(reordered), 7)
        self.assertFalse(result["ok"])
        self.assertIn("order", result["error"])

    def test_zero_expected_disables_assertion(self):
        self.assertTrue(verify_boot.judge_selftest("", 0)["ok"])


class InitStageAssertTests(unittest.TestCase):

    def test_seven_core_stages_accepted(self):
        text = "\r\n".join(
            "[init] stage=%s status=ok elapsed_ms=1" % name
            for name in verify_boot.INIT_STAGE_ORDER)
        self.assertTrue(verify_boot.judge_init_stages(text)["ok"])

    def test_failed_stage_rejected(self):
        text = "\r\n".join(
            "[init] stage=%s status=ok elapsed_ms=1" % name
            for name in verify_boot.INIT_STAGE_ORDER)
        bad = text.replace("stage=vfs status=ok", "stage=vfs status=fail")
        result = verify_boot.judge_init_stages(bad)
        self.assertFalse(result["ok"])
        self.assertIn("vfs", result["error"])

    def test_missing_stage_rejected(self):
        text = "\r\n".join(
            "[init] stage=%s status=ok elapsed_ms=1" % name
            for name in verify_boot.INIT_STAGE_ORDER[:-1])
        result = verify_boot.judge_init_stages(text)
        self.assertFalse(result["ok"])
        self.assertIn("vfs", result["error"])


class GateStructureTests(unittest.TestCase):

    def test_frozen_baseline_consistent(self):
        ok, text = fsos._k0_baseline_check(ROOT / "build" / "gates" / "K0")
        self.assertTrue(ok, text)

    def test_meta_has_required_fields(self):
        meta = fsos._k0_meta(ROOT / "build" / "gates" / "K0")
        for key in ("batch", "kernel_sectors", "delta_vs_baseline"):
            self.assertIn(key, meta)
        self.assertEqual(meta["batch"], "kernel_completion")

    def test_gate_json_shape_when_present(self):
        path = ROOT / "build" / "gates" / "K0" / "gate.json"
        if not path.is_file():
            self.skipTest("gate.json not produced yet")
        data = json.loads(path.read_text(encoding="utf-8"))
        self.assertIn("verdict", data)
        self.assertIn("results", data)
        for key in ("batch", "kernel_sectors", "delta_vs_baseline"):
            self.assertIn(key, data)


if __name__ == "__main__":
    unittest.main()
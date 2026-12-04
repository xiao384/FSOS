#!/usr/bin/env python3
"""test_par_layout_guard.py - M0-T3 既有 LBA 零改动与分区角色/l模板契约。"""
import os
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))

import layout_guard  # noqa: E402
import make_uefi_disk  # noqa: E402
import artifact_check  # noqa: E402


class ParLayoutGuardTests(unittest.TestCase):

    def test_existing_lbas_unchanged(self):
        self.assertEqual(layout_guard.check_existing_lbas(), {})

    def test_partition_roles_defined(self):
        self.assertEqual(layout_guard.check_partition_roles(), [])

    def test_no_absolute_fs2_lba_in_layout(self):
        self.assertTrue(layout_guard.check_no_fs2_lba())

    def test_artifact_check_accepts_partition_template(self):
        template = make_uefi_disk.partition_template()
        self.assertEqual(len(template), 4)
        roles = {item["role"] for item in template}
        self.assertEqual(roles, {"esp", "system", "data", "recovery"})
        for item in template:
            self.assertNotIn("lba", item)
            self.assertNotIn("start_lba", item)

    def test_esp_reserved_clusters_not_taken(self):
        template = make_uefi_disk.partition_template()
        for item in template:
            self.assertNotIn("esp_start", item)
            self.assertNotIn("esp_sectors", item)
        self.assertGreaterEqual(make_uefi_disk.GPT_ENTRY_CAPACITY, 4)
        self.assertEqual(make_uefi_disk.ESP_START, 34)


if __name__ == "__main__":
    unittest.main()
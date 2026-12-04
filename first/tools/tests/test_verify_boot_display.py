#!/usr/bin/env python3
"""test_verify_boot_display.py - verify_boot 显示验证扩展 (P2.5 / FR-DISP-10)"""
import json
import pathlib
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import verify_boot as vb


class FakeProc:
    def poll(self):
        return None

    def terminate(self):
        pass

    def wait(self, timeout=None):
        return 0

    def kill(self):
        pass


DISP_OK = ("[disp] path=GOP req=1920x1080 act=1920x1080 "
           "src=default reason=ok cand=23 safe=0\n")


class VerifyBootDisplayTests(unittest.TestCase):

    def setUp(self):
        # Host discovery can itself spawn a process on Windows. Keep these
        # QEMU-only mocks independent of platform.uname's process/cache state.
        for name in ("detect", "new"):
            patcher = patch.object(vb, name)
            patcher.start()
            self.addCleanup(patcher.stop)

    def test_default_command_preserves_disk(self):
        cmd = vb.build_qemu_cmd("qemu", "output/image.img", "ser.log")
        self.assertEqual(cmd, [
            "qemu", "-snapshot", "-drive", "file=output/image.img,format=raw",
            "-serial", "file:ser.log", "-m", "256", "-display", "none",
            "-no-reboot"])
        with_gdb = vb.build_qemu_cmd("qemu", "output/image.img", "ser.log",
                                     with_gdb=True)
        self.assertEqual(with_gdb[-2:], ["-gdb", "tcp::12390"])

    def test_uefi_command_uses_pflash_without_fallback(self):
        cmd = vb.build_qemu_cmd("qemu", "output/uefi_disk.img", "ser.log",
                                firmware="uefi", ovmf_code="CODE.fd",
                                ovmf_vars="VARS.fd", display_device="std",
                                resolution=(1920, 1080), vgamem_mb=32)
        self.assertIn("if=pflash,format=raw,readonly=on,file=CODE.fd", cmd)
        self.assertIn("if=pflash,format=raw,file=VARS.fd", cmd)
        self.assertIn("-vga", cmd)
        self.assertIn("VGA.vgamem_mb=32", cmd)
        self.assertNotIn("-bios", cmd)

    def test_uefi_requires_ovmf(self):
        with tempfile.TemporaryDirectory() as tmp:
            image = pathlib.Path(tmp) / "disk.img"
            image.write_bytes(b"\0" * 512)
            with patch.object(vb, "resolve_ovmf", return_value=(None, None)), \
                    patch.object(vb, "_find_qemu", return_value="qemu"), \
                    patch.object(vb.subprocess, "Popen") as popen:
                rc = vb.verify_image(str(image), firmware="uefi", with_gdb=False)
        self.assertEqual(rc, 2)
        popen.assert_not_called()

    def test_resolution_mismatch_fails(self):
        report = vb.judge_display(DISP_OK.replace("act=1920x1080", "act=640x480"),
                                  (1920, 1080))
        self.assertFalse(report["ok"])
        self.assertIn("actual", report["error"])
        self.assertTrue(vb.judge_display(DISP_OK, (1920, 1080))["ok"])
        no_disp = vb.judge_display("", (1920, 1080))
        self.assertFalse(no_disp["ok"])
        self.assertEqual(no_disp["error"], "no [disp] line")

    def test_no_silent_fallback_on_vbe(self):
        with tempfile.TemporaryDirectory() as tmp:
            image = pathlib.Path(tmp) / "disk.img"
            image.write_bytes(b"\0" * 512)
            with patch.object(vb, "resolve_ovmf", return_value=(None, None)), \
                    patch.object(vb, "_find_qemu", return_value="qemu"), \
                    patch.object(vb.subprocess, "Popen") as popen:
                rc = vb.verify_image(str(image), firmware="uefi",
                                     resolution="1920x1080", with_gdb=False)
        self.assertEqual(rc, 2)
        popen.assert_not_called()

    def test_report_schema(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = pathlib.Path(tmp)
            image = tmp_path / "uefi_disk.img"
            image.write_bytes(b"\0" * 512)

            def fake_popen(cmd, **kwargs):
                serial = next(a[5:] for a in cmd if a.startswith("file:"))
                pathlib.Path(serial).write_text("FSOS_BOOT_OK\n" + DISP_OK,
                                                encoding="utf-8")
                return FakeProc()

            with patch.object(vb, "REPO", str(tmp_path)), \
                    patch.object(vb, "resolve_ovmf",
                                 return_value=("CODE.fd", None)), \
                    patch.object(vb, "_find_qemu", return_value="qemu"), \
                    patch.object(vb.subprocess, "Popen", side_effect=fake_popen), \
                    patch.object(vb.time, "sleep", return_value=None):
                rc = vb.verify_image(str(image), firmware="uefi",
                                     display_device="std",
                                     resolution="1920x1080", vgamem_mb=32,
                                     with_gdb=False)
            self.assertEqual(rc, 0)
            reports = list((tmp_path / "build" / "verify").glob("*/display.json"))
            self.assertEqual(len(reports), 1)
            data = json.loads(reports[0].read_text(encoding="utf-8"))
            for field in ("requested", "actual", "path", "firmware", "device",
                          "vgamem_mb", "verdict", "high_res_verified", "serial",
                          "cmd"):
                self.assertIn(field, data)
            self.assertEqual(data["requested"], "1920x1080")
            self.assertEqual(data["actual"], "1920x1080")
            self.assertEqual(data["path"], "GOP")
            self.assertEqual(data["firmware"], "uefi")
            self.assertEqual(data["verdict"], "PASS")
            self.assertTrue(data["high_res_verified"])


if __name__ == "__main__":
    unittest.main()

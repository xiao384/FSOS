#!/usr/bin/env python3
"""Exercise verifier failures without launching a VM or touching a boot disk."""
import io
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest
from contextlib import ExitStack, redirect_stderr, redirect_stdout
from unittest.mock import Mock, patch

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import verify_boot as vb


def process_stub(exit_code=None):
    process = Mock()
    process.poll.return_value = exit_code
    process.wait.return_value = 0
    return process


class VerifyBootReliabilityTests(unittest.TestCase):
    def setUp(self):
        self.stack = ExitStack()
        self.addCleanup(self.stack.close)
        self.directory = pathlib.Path(self.stack.enter_context(tempfile.TemporaryDirectory()))
        self.image = self.directory / "disk.img"
        self.image.write_bytes(b"unchanged disk")
        self.stack.enter_context(patch.object(vb, "REPO", str(self.directory)))
        self.stack.enter_context(patch.object(vb, "detect"))
        self.stack.enter_context(patch.object(vb, "new"))
        self.stack.enter_context(patch.object(vb, "_find_qemu", return_value="qemu"))
        self.output = io.StringIO()
        self.stack.enter_context(redirect_stdout(self.output))
        self.stack.enter_context(redirect_stderr(self.output))

    def reports(self):
        return [json.loads(path.read_text(encoding="utf-8"))
                for path in sorted((self.directory / "build" / "verify").glob("*/display.json"))]

    def verify(self, **kwargs):
        return vb.verify_image(str(self.image), with_gdb=False, **kwargs)

    def launch(self, process, payload=vb.BOOT_SENTINEL):
        def fake_popen(cmd, **kwargs):
            serial = pathlib.Path(cmd[cmd.index("-serial") + 1][5:])
            self.assertEqual(serial.read_bytes(), b"")
            serial.write_bytes(payload)
            return process
        return fake_popen

    def test_repeated_runs_cannot_reuse_old_sentinel_or_report(self):
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub())):
            self.assertEqual(self.verify(timeout=0.001), 0)
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(), b"")):
            self.assertEqual(self.verify(timeout=0.001), 3)
        reports = self.reports()
        self.assertEqual(len(reports), 2)
        self.assertEqual({report["verdict"] for report in reports}, {"PASS", "FAIL"})
        self.assertEqual(len({report["serial"] for report in reports}), 2)
        self.assertEqual(self.image.read_bytes(), b"unchanged disk")

    def test_all_boot_modes_use_snapshot(self):
        for name, kwargs in (("disk.img", {}), ("disk.vmdk", {}), ("disk.iso", {}),
                             ("disk.img", {"firmware": "uefi", "ovmf_code": "CODE.fd",
                                           "ovmf_vars": "VARS.fd"})):
            with self.subTest(name=name, kwargs=kwargs):
                self.assertIn("-snapshot", vb.build_qemu_cmd("qemu", name, "serial.log", **kwargs))

    def test_iso_data_disk_is_explicit_snapshot_and_recorded(self):
        self.image = self.directory / "boot.iso"
        self.image.write_bytes(b"boot ISO")
        for name, fmt in (("data.img", "raw"), ("data.VMDK", "vmdk"),
                          ("data,readonly=off.img", "raw")):
            with self.subTest(name=name):
                disk = self.directory / name
                disk.write_bytes(b"original disk bytes")
                with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub())) as launch:
                    self.assertEqual(self.verify(data_disk=str(disk)), 0)
                cmd = launch.call_args.args[0]
                self.assertIn("-snapshot", cmd)
                self.assertEqual(cmd[cmd.index("-cdrom") + 1], str(self.image))
                self.assertEqual(cmd[cmd.index("-boot") + 1], "order=d,strict=on")
                self.assertEqual(cmd.count("-drive"), 1)
                path = str(disk.resolve()).replace("\\", "/").replace(",", ",,")
                self.assertEqual(cmd[cmd.index("-drive") + 1],
                                 "if=ide,index=0,media=disk,format=%s,file=%s" % (fmt, path))
                report = next(item for item in self.reports() if item["cmd"] == cmd)
                self.assertEqual(report["data_disk"], str(disk.resolve()))
                self.assertEqual(disk.read_bytes(), b"original disk bytes")
        self.assertEqual(self.image.read_bytes(), b"boot ISO")

    def test_cdrom_mode_allows_iso_without_iso_extension(self):
        disk = self.directory / "data.raw"
        disk.write_bytes(b"data")
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub())) as launch:
            self.assertEqual(self.verify(mode="cdrom", data_disk=str(disk)), 0)
        self.assertIn("-cdrom", launch.call_args.args[0])

    def test_iso_has_no_implicit_data_disk(self):
        self.image = self.directory / "boot.iso"
        self.image.write_bytes(b"boot ISO")
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub())) as launch:
            self.assertEqual(self.verify(), 0)
        self.assertNotIn("-drive", launch.call_args.args[0])
        self.assertIsNone(self.reports()[0]["data_disk"])

    def test_invalid_data_disk_never_launches_qemu(self):
        self.image = self.directory / "boot.iso"
        self.image.write_bytes(b"boot ISO")
        disk = self.directory / "data.img"
        disk.write_bytes(b"data")
        other_iso = self.directory / "other.iso"
        other_iso.write_bytes(b"other ISO")
        cases = [
            ({"data_disk": str(self.directory / "missing.img")}, "not a regular file"),
            ({"data_disk": str(self.directory)}, "not a regular file"),
            ({"data_disk": str(self.image)}, "must differ"),
            ({"data_disk": str(other_iso)}, "not an ISO"),
            ({"data_disk": str(disk), "firmware": "uefi"}, "requires BIOS"),
            ({"data_disk": str(disk), "mode": "uefi"}, "requires BIOS"),
            ({"data_disk": str(disk), "mode": "drive"}, "requires BIOS"),
        ]
        for kwargs, message in cases:
            with self.subTest(kwargs=kwargs), patch.object(vb.subprocess, "Popen") as launch:
                self.assertEqual(self.verify(**kwargs), 2)
                launch.assert_not_called()
                self.assertIn(message, self.output.getvalue())
        self.assertEqual(self.reports(), [])

    def test_data_disk_cannot_alias_boot_iso_via_hardlink(self):
        self.image = self.directory / "boot.iso"
        self.image.write_bytes(b"boot ISO")
        alias = self.directory / "alias.img"
        try:
            os.link(self.image, alias)
        except OSError as exc:
            self.skipTest("hardlinks unavailable: %s" % exc)
        with patch.object(vb.subprocess, "Popen") as launch:
            self.assertEqual(self.verify(data_disk=str(alias)), 2)
        launch.assert_not_called()
        self.assertIn("must differ", self.output.getvalue())

    def test_data_disk_requires_optical_boot_and_builder_rejects_uefi(self):
        disk = self.directory / "data.img"
        disk.write_bytes(b"data")
        with patch.object(vb.subprocess, "Popen") as launch:
            self.assertEqual(self.verify(data_disk=str(disk)), 2)
        launch.assert_not_called()
        for image, kwargs in (("disk.img", {}), ("boot.iso", {"firmware": "uefi"})):
            with self.subTest(image=image, kwargs=kwargs), self.assertRaisesRegex(ValueError, "requires BIOS"):
                vb.build_qemu_cmd("qemu", image, "serial.log", data_disk=str(disk), **kwargs)

    def test_standalone_cli_resolves_and_forwards_data_disk(self):
        with patch.object(vb, "verify_image", return_value=0) as verify, \
                patch.object(sys, "argv", ["verify_boot.py", "iso/FSOS.iso", "--mode", "cdrom",
                                            "--data-disk", "output/image.img", "--no-gdb"]):
            self.assertEqual(vb.main(), 0)
        self.assertEqual(pathlib.Path(verify.call_args.kwargs["data_disk"]),
                         ROOT / "output/image.img")
        self.assertEqual(verify.call_args.kwargs["mode"], "cdrom")

    def test_early_exit_is_immediate_failure_even_with_sentinel(self):
        process = process_stub(1)
        launch = self.launch(process)

        def fail(cmd, **kwargs):
            kwargs["stderr"].write(b"could not open disk: permission denied\n")
            return launch(cmd, **kwargs)

        with patch.object(vb.subprocess, "Popen", side_effect=fail), \
                patch.object(vb.time, "sleep") as sleep:
            self.assertEqual(self.verify(timeout=300), 3)
        sleep.assert_not_called()
        process.terminate.assert_not_called()
        process.wait.assert_called_once_with(timeout=5)
        report = self.reports()[0]
        self.assertEqual(report["qemu_exit_code"], 1)
        self.assertIn("QEMU exited", report["error"])
        self.assertIn("permission denied", pathlib.Path(report["qemu_stderr"]).read_text())
        self.assertIn("permission denied", self.output.getvalue())

    def test_clean_early_exit_without_sentinel_is_failure(self):
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(0), b"")), \
                patch.object(vb.time, "sleep") as sleep:
            self.assertEqual(self.verify(timeout=300), 3)
        sleep.assert_not_called()
        self.assertEqual(self.reports()[0]["qemu_exit_code"], 0)

    def test_launch_failure_is_reported(self):
        with patch.object(vb.subprocess, "Popen", side_effect=OSError("executable disappeared")):
            self.assertEqual(self.verify(), 3)
        self.assertIn("executable disappeared", self.output.getvalue())
        self.assertIn("cannot run QEMU", self.reports()[0]["error"])

    def test_exit_during_settle_fails(self):
        process = process_stub()
        process.poll.side_effect = [None, 7, 7]
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process)), \
                patch.object(vb.time, "sleep", return_value=None):
            self.assertEqual(self.verify(settle=10), 3)
        self.assertEqual(self.reports()[0]["qemu_exit_code"], 7)

    def test_fatal_kernel_diagnostic_rejects_sentinel(self):
        for diagnostic in (b"*** EXCEPTION #0x0000000D: general protection",
                           b"[dump] reason=nmi vector=0x0000000000000000"):
            with self.subTest(diagnostic=diagnostic):
                payload = vb.BOOT_SENTINEL + b"\r\n" + diagnostic
                with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(), payload)), \
                        patch.object(vb.time, "sleep") as sleep:
                    self.assertEqual(self.verify(settle=30), 3)
                sleep.assert_not_called()
        self.assertTrue(all(report["verdict"] == "FAIL" for report in self.reports()))
        self.assertTrue(all("fatal kernel diagnostic" in report["error"] for report in self.reports()))
        self.assertNotIn("[verify] PASS:", self.output.getvalue())

    def test_exception_after_sentinel_during_settle_is_rejected(self):
        serial_files = []
        def launch(cmd, **kwargs):
            serial_files.append(pathlib.Path(cmd[cmd.index("-serial") + 1][5:]))
            return self.launch(process_stub())(cmd, **kwargs)
        def crash(_):
            with serial_files[0].open("ab") as stream:
                stream.write(b"\n*** EXCEPTION #0x0000000D: general protection\n")
        with patch.object(vb.subprocess, "Popen", side_effect=launch), \
                patch.object(vb.time, "sleep", side_effect=crash):
            self.assertEqual(self.verify(settle=30), 3)
        self.assertIn("general protection", self.reports()[0]["error"])

    def test_recovered_user_fault_and_warnings_are_not_kernel_halts(self):
        payload = (vb.BOOT_SENTINEL + b"\n*** RING3 FAULT #0x0000000E pid=2\n"
                   b"fault: ring3 exception #14 -> kill process\n"
                   b"[guard] status=degraded reason=wp-conflict\n")
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(), payload)):
            self.assertEqual(self.verify(), 0)

    def test_final_serial_bytes_cannot_hide_exception(self):
        process = process_stub()
        def launch(cmd, **kwargs):
            serial = pathlib.Path(cmd[cmd.index("-serial") + 1][5:])
            process.wait.side_effect = lambda timeout: serial.write_bytes(
                vb.BOOT_SENTINEL + b"\n*** EXCEPTION #0x0000000E: page fault\n")
            return self.launch(process)(cmd, **kwargs)
        with patch.object(vb.subprocess, "Popen", side_effect=launch):
            self.assertEqual(self.verify(), 3)
        self.assertIn("page fault", self.reports()[0]["error"])

    def test_kill_is_followed_by_wait(self):
        process = process_stub()
        process.wait.side_effect = [subprocess.TimeoutExpired("qemu", 5), 0]
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process)):
            self.assertEqual(self.verify(), 0)
        process.terminate.assert_called_once_with()
        process.kill.assert_called_once_with()
        self.assertEqual(process.wait.call_count, 2)

    def test_uefi_vars_are_copied_then_cleaned_on_success_and_launch_failure(self):
        variables = self.directory / "original-vars.fd"
        variables.write_bytes(b"original variables")
        copies = []

        for should_fail in (False, True):
            with self.subTest(launch_fails=should_fail):
                def launch(cmd, **kwargs):
                    entry = next(arg for arg in cmd if arg.startswith("if=pflash,format=raw,file="))
                    copied = pathlib.Path(entry.split("file=", 1)[1])
                    copies.append(copied)
                    self.assertEqual(copied.read_bytes(), variables.read_bytes())
                    copied.write_bytes(b"modified variables")
                    if should_fail:
                        raise OSError("launch failed")
                    return self.launch(process_stub())(cmd, **kwargs)

                with patch.object(vb, "resolve_ovmf", return_value=("CODE.fd", str(variables))), \
                        patch.object(vb.subprocess, "Popen", side_effect=launch):
                    self.assertEqual(self.verify(firmware="uefi"), 3 if should_fail else 0)
                self.assertFalse(copies[-1].parent.exists())
                self.assertEqual(variables.read_bytes(), b"original variables")

    def test_interrupt_reaps_qemu_and_removes_uefi_copy(self):
        variables = self.directory / "original-vars.fd"
        variables.write_bytes(b"original variables")
        process = process_stub()
        copies = []

        def launch(cmd, **kwargs):
            entry = next(arg for arg in cmd if arg.startswith("if=pflash,format=raw,file="))
            copies.append(pathlib.Path(entry.split("file=", 1)[1]))
            return self.launch(process, b"")(cmd, **kwargs)

        with patch.object(vb, "resolve_ovmf", return_value=("CODE.fd", str(variables))), \
                patch.object(vb.subprocess, "Popen", side_effect=launch), \
                patch.object(vb.time, "sleep", side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt):
                self.verify(firmware="uefi")
        process.terminate.assert_called_once_with()
        process.wait.assert_called_once_with(timeout=5)
        self.assertFalse(copies[0].parent.exists())

    def test_serial_export_contains_final_shutdown_bytes(self):
        process = process_stub()
        serial_files = []

        def launch(cmd, **kwargs):
            serial_files.append(pathlib.Path(cmd[cmd.index("-serial") + 1][5:]))
            process.wait.side_effect = lambda timeout: serial_files[-1].write_bytes(
                vb.BOOT_SENTINEL + b"\nfinal output\n")
            return self.launch(process)(cmd, **kwargs)

        destination = self.directory / "export" / "serial.log"
        with patch.object(vb.subprocess, "Popen", side_effect=launch):
            self.assertEqual(self.verify(serial_out=str(destination)), 0)
        self.assertEqual(destination.read_bytes(), vb.BOOT_SENTINEL + b"\nfinal output\n")

    def test_timeout_uses_monotonic_clock(self):
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(), b"")), \
                patch.object(vb.time, "monotonic", side_effect=[0, 0, 1]), \
                patch.object(vb.time, "time", side_effect=AssertionError("wall clock used")), \
                patch.object(vb.time, "sleep", return_value=None):
            self.assertEqual(self.verify(timeout=1), 3)
        self.assertIn("FSOS_BOOT_OK not found", self.reports()[0]["error"])

    def test_invalid_resolution_is_a_parameter_failure(self):
        with patch.object(vb.subprocess, "Popen") as launch:
            self.assertEqual(self.verify(resolution="invalid"), 2)
        launch.assert_not_called()

    def test_invalid_timeout_settle_or_selftest_count_never_launches(self):
        for kwargs in ({"timeout": 0}, {"timeout": -1}, {"timeout": float("nan")},
                       {"settle": -1}, {"settle": float("inf")},
                       {"assert_selftest": -1}, {"assert_selftest": 8},
                       {"assert_selftest": 1.5}):
            with self.subTest(kwargs=kwargs), patch.object(vb.subprocess, "Popen") as launch:
                self.assertEqual(self.verify(**kwargs), 2)
                launch.assert_not_called()

    def test_gdb_rip_is_diagnostic_when_kernel_or_user_code_is_above_old_limit(self):
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub())), \
                patch.object(vb, "_read_rip", return_value=0x400000):
            self.assertEqual(vb.verify_image(str(self.image), with_gdb=True), 0)
        self.assertEqual(self.reports()[0]["rip"], "0x400000")

    def test_cli_does_not_accept_unknown_result_as_success(self):
        with patch.object(vb, "verify_image", return_value=None), \
                patch.object(sys, "argv", ["verify_boot.py", str(self.image)]):
            self.assertEqual(vb.main(), 3)

    def test_failed_or_unknown_selftest_status_rejects_sentinel(self):
        records = ["[selftest] name=%s status=ok reason=ok" % name
                   for name in vb.SELFTEST_ORDER]
        for status in ("fail", "unknown"):
            with self.subTest(status=status):
                records[-1] = "[selftest] name=fsmount status=%s reason=notready" % status
                payload = vb.BOOT_SENTINEL + b"\n" + "\n".join(records).encode()
                with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(), payload)):
                    self.assertEqual(self.verify(assert_selftest=7), 3)
        self.assertTrue(all(report["verdict"] == "FAIL" for report in self.reports()))
        self.assertNotIn("[verify] PASS:", self.output.getvalue())

    def test_valid_selftest_skip_is_reported_without_claiming_all_passed(self):
        payload = vb.BOOT_SENTINEL + b"\n[selftest] name=memtopo status=skip reason=unsupported\n"
        with patch.object(vb.subprocess, "Popen", side_effect=self.launch(process_stub(), payload)):
            self.assertEqual(self.verify(assert_selftest=1), 0)
        selftest = self.reports()[0]["selftest"]
        self.assertEqual(selftest["skipped"], ["memtopo"])
        self.assertFalse(selftest["all_passed"])
        self.assertIn("selftest skipped: memtopo", self.output.getvalue())

    def test_invalid_selftest_skip_reason_is_rejected(self):
        result = vb.judge_selftest("[selftest] name=memtopo status=skip reason=ok", 1)
        self.assertFalse(result["ok"])


if __name__ == "__main__":
    unittest.main()

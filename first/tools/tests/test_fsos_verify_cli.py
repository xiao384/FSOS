"""The public CLI must not report an uncertain or unavailable verifier as PASS."""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import fsos


class VerifyCliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.image = Path(self.tmp.name) / "disk.img"
        self.image.write_bytes(b"\0" * 512)

    def test_only_explicit_success_passes(self):
        for result in (None, 2, 3, 0):
            with self.subTest(result=result), patch.object(
                    fsos, "_load_verify", return_value=Mock(return_value=result)):
                rc = fsos.main(["verify", str(self.image), "--no-gdb"])
                self.assertEqual(rc, 0 if result == 0 else fsos.EXIT_RUN)

    def test_missing_verifier_does_not_launch_fallback(self):
        stderr = io.StringIO()
        with patch.object(fsos, "_load_verify", side_effect=ImportError("broken verifier")), \
                patch.object(fsos.subprocess, "Popen") as popen, \
                redirect_stderr(stderr):
            rc = fsos.main(["verify", str(self.image), "--firmware", "uefi"])
        self.assertEqual(rc, fsos.EXIT_RUN)
        popen.assert_not_called()
        self.assertIn("broken verifier", stderr.getvalue())

    def test_strict_boot_options_reach_verifier(self):
        verifier = Mock(return_value=0)
        log = str(Path(self.tmp.name) / "serial.log")
        with patch.object(fsos, "_load_verify", return_value=verifier):
            rc = fsos.main([
                "verify", str(self.image), "--no-gdb", "--timeout", "45",
                "--assert-selftest", "7", "--assert-init-stages",
                "--serial-out", log, "--no-hpet", "--settle", "2",
            ])
        self.assertEqual(rc, 0)
        verifier.assert_called_once_with(
            str(self.image), timeout=45, mode="auto", smoke=False, with_gdb=False,
            firmware="auto", display_device=None, resolution=None, vgamem_mb=None,
            settle=2.0, assert_selftest=7, assert_init_stages=True,
            serial_out=log, no_hpet=True, data_disk=None)

    def test_data_disk_paths_reach_verifier(self):
        verifier = Mock(return_value=0)
        for supplied, expected in (("output/data.img", str(Path(fsos.REPO) / "output/data.img")),
                                   (str(self.image), str(self.image))):
            with self.subTest(path=supplied), patch.object(fsos, "_load_verify", return_value=verifier):
                rc = fsos.main(["verify", str(self.image), "--mode", "cdrom",
                                "--data-disk", supplied, "--no-gdb"])
            self.assertEqual(rc, 0)
            self.assertEqual(Path(verifier.call_args.kwargs["data_disk"]), Path(expected))
            self.assertEqual(verifier.call_args.kwargs["mode"], "cdrom")

    def test_missing_image_never_starts_verifier(self):
        self.image.unlink()
        with patch.object(fsos, "_load_verify") as load, redirect_stderr(io.StringIO()):
            self.assertEqual(fsos.main(["verify", str(self.image)]), fsos.EXIT_VERIFY)
        load.assert_not_called()

    def test_run_rejects_uncertain_result(self):
        with patch.object(fsos, "_load_verify", return_value=Mock(return_value=None)):
            self.assertEqual(fsos.cmd_run_impl(str(self.image)), fsos.EXIT_RUN)

    def test_run_does_not_bypass_missing_verifier(self):
        with patch.object(fsos, "_load_verify", side_effect=ImportError("broken verifier")), \
                patch.object(fsos.subprocess, "run") as run, redirect_stderr(io.StringIO()):
            self.assertEqual(fsos.cmd_run_impl(str(self.image)), fsos.EXIT_RUN)
        run.assert_not_called()


if __name__ == "__main__":
    unittest.main()

"""VMware packaging tests use tiny fixtures and a fake converter."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import connectivity_vm as vm


class ConnectivityVmTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.image = self.root / "image with spaces.img"
        self.image.write_bytes(b"\0" * 510 + b"\x55\xaa")
        self.out = self.root / "VM with spaces"

    def convert(self, cmd, **kwargs):
        self.assertEqual(kwargs, dict(capture_output=True, text=True, shell=False))
        self.assertEqual(cmd[-2], str(self.image.resolve()))
        Path(cmd[-1]).write_bytes(b"fake monolithic VMDK")
        return subprocess.CompletedProcess(cmd, 0, "", "")

    def prepare(self, **kwargs):
        with patch.object(vm, "resolve_qemu_img", return_value="C:/QEMU tools/qemu-img.exe"), \
                patch.object(vm.subprocess, "run", side_effect=self.convert) as run:
            result = vm.prepare(self.image, self.out, **kwargs)
        return result, run

    def test_package_has_relative_disk_bios_e1000_nat_and_log(self):
        original = self.image.read_bytes()
        result, run = self.prepare()
        config = Path(result["vmx"]).read_text(encoding="utf-8")
        for field in ('firmware = "bios"', 'ide0:0.fileName = "FSOS-connectivity.vmdk"',
                      'ethernet0.virtualDev = "e1000"', 'ethernet0.connectionType = "nat"',
                      'serial0.fileName = "vmware-serial.log"', 'serial1.present = "FALSE"'):
            self.assertIn(field, config)
        self.assertNotIn("RemoteDisplay", config)
        self.assertEqual(self.image.read_bytes(), original)
        self.assertIn("subformat=monolithicSparse,adapter_type=ide", run.call_args.args[0])
        self.assertEqual(list(self.out.glob(".fsos-convert-*")), [])

    def test_optional_bluetooth_uses_client_application_com2_pipe(self):
        result, _ = self.prepare(bluetooth_windows=True)
        config = Path(result["vmx"]).read_text(encoding="utf-8")
        self.assertIn('serial1.fileName = "' + vm.DEFAULT_PIPE + '"', config)
        self.assertIn('serial1.pipe.endPoint = "client"', config)
        self.assertIn('serial1.pipe.client.application = "TRUE"', config)
        self.assertEqual(result["pipe"], vm.DEFAULT_PIPE)

    def test_existing_disk_and_config_are_preserved_without_explicit_replace(self):
        self.out.mkdir()
        for name in (vm.DISK_NAME, vm.VMX_NAME):
            target = self.out / name
            target.write_bytes(b"keep saved guest data")
        with patch.object(vm.subprocess, "run") as run:
            with self.assertRaises(FileExistsError):
                vm.prepare(self.image, self.out)
            run.assert_not_called()
        self.assertEqual((self.out / vm.DISK_NAME).read_bytes(), b"keep saved guest data")

    def test_explicit_replace_and_failed_conversion_preserve_old_disk(self):
        self.prepare()
        old = (self.out / vm.DISK_NAME).read_bytes()
        with patch.object(vm, "resolve_qemu_img", return_value="qemu-img"), \
                patch.object(vm.subprocess, "run", return_value=subprocess.CompletedProcess([], 1, "", "bad image")):
            with self.assertRaisesRegex(RuntimeError, "bad image"):
                vm.prepare(self.image, self.out, replace=True)
        self.assertEqual((self.out / vm.DISK_NAME).read_bytes(), old)
        self.prepare(replace=True, bluetooth_windows=True)
        self.assertIn('serial1.present = "TRUE"', (self.out / vm.VMX_NAME).read_text())

    def test_vmware_lock_blocks_replace(self):
        self.out.mkdir()
        (self.out / (vm.VMX_NAME + ".lck")).mkdir()
        with self.assertRaisesRegex(RuntimeError, "lock"):
            vm.prepare(self.image, self.out, replace=True)

    def test_snapshot_chain_blocks_base_replacement(self):
        self.out.mkdir()
        (self.out / "FSOS-connectivity-000001.vmdk").write_bytes(b"snapshot")
        with self.assertRaisesRegex(RuntimeError, "Snapshot"):
            vm.prepare(self.image, self.out, replace=True)

    def test_malformed_image_or_pipe_cannot_publish_package(self):
        self.image.write_bytes(b"not a boot disk")
        with self.assertRaisesRegex(ValueError, "55AA"):
            vm.prepare(self.image, self.out)
        for pipe in (r"\\server\pipe\fsos", '\\pipe\\fsos"\nserial0.present="FALSE'):
            with self.assertRaises(ValueError):
                vm.vmx_text(True, pipe)
        self.assertFalse(self.out.exists())

    def test_converter_fake_success_is_an_error(self):
        with patch.object(vm, "resolve_qemu_img", return_value="qemu-img"), \
                patch.object(vm.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "", "")):
            with self.assertRaisesRegex(RuntimeError, "without producing"):
                vm.prepare(self.image, self.out)
        self.assertFalse((self.out / vm.VMX_NAME).exists())

    def test_tool_override_with_spaces_and_fixed_defaults(self):
        tool = self.root / "tool directory" / "qemu-img.exe"
        tool.parent.mkdir()
        tool.write_bytes(b"fixture")
        self.assertEqual(vm.resolve_qemu_img(str(tool)), str(tool.resolve()))
        self.assertEqual(vm.parser().parse_args(["prepare"]).image, vm.DEFAULT_IMAGE)
        with patch.dict(os.environ, {"FSOS_QEMU_IMG": str(tool)}):
            self.assertEqual(vm.resolve_qemu_img(), str(tool.resolve()))

    def test_serve_subcommand_delegates_only_when_explicit(self):
        with patch("windows_bluetooth.main", return_value=0) as serve:
            self.assertEqual(vm.main(["serve-bluetooth"]), 0)
        serve.assert_called_once_with(["serve", "--pipe", vm.DEFAULT_PIPE])


if __name__ == "__main__":
    unittest.main()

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
        kwargs.setdefault("firmware", "bios")
        kwargs.setdefault("run_check", False)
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
                vm.prepare(self.image, self.out, firmware="bios", run_check=False)
            run.assert_not_called()
        self.assertEqual((self.out / vm.DISK_NAME).read_bytes(), b"keep saved guest data")

    def test_explicit_replace_and_failed_conversion_preserve_old_disk(self):
        self.prepare()
        old = (self.out / vm.DISK_NAME).read_bytes()
        with patch.object(vm, "resolve_qemu_img", return_value="qemu-img"), \
                patch.object(vm.subprocess, "run", return_value=subprocess.CompletedProcess([], 1, "", "bad image")):
            with self.assertRaisesRegex(RuntimeError, "bad image"):
                vm.prepare(self.image, self.out, replace=True, firmware="bios", run_check=False)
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

    def test_suspended_or_snapshot_memory_state_blocks_replacement(self):
        self.out.mkdir()
        for suffix in (".vmss", ".vmsn"):
            with self.subTest(suffix=suffix):
                saved = self.out / ("VM state" + suffix)
                saved.write_bytes(b"saved guest memory")
                with patch.object(vm.subprocess, "run") as run:
                    with self.assertRaisesRegex(RuntimeError, "Suspended/snapshot"):
                        vm.prepare(self.image, self.out, replace=True)
                    run.assert_not_called()
                self.assertEqual(saved.read_bytes(), b"saved guest memory")
                saved.unlink()

    def test_malformed_image_or_pipe_cannot_publish_package(self):
        self.image.write_bytes(b"not a boot disk")
        with self.assertRaisesRegex(ValueError, "55AA"):
            vm.prepare(self.image, self.out, firmware="bios", run_check=False)
        for pipe in (r"\\server\pipe\fsos", '\\pipe\\fsos"\nserial0.present="FALSE'):
            with self.assertRaises(ValueError):
                vm.vmx_text(True, pipe)
        self.assertFalse(self.out.exists())

    def test_converter_fake_success_is_an_error(self):
        with patch.object(vm, "resolve_qemu_img", return_value="qemu-img"), \
                patch.object(vm.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "", "")):
            with self.assertRaisesRegex(RuntimeError, "without producing"):
                vm.prepare(self.image, self.out, firmware="bios", run_check=False)
        self.assertFalse((self.out / vm.VMX_NAME).exists())

    def test_tool_override_with_spaces_and_fixed_defaults(self):
        tool = self.root / "tool directory" / "qemu-img.exe"
        tool.parent.mkdir()
        tool.write_bytes(b"fixture")
        self.assertEqual(vm.resolve_qemu_img(str(tool)), str(tool.resolve()))
        args = vm.parser().parse_args(["prepare"])
        self.assertEqual(args.image, vm.DEFAULT_IMAGE)
        self.assertEqual(args.firmware, "uefi")
        self.assertEqual(args.target_resolution, "1920x1080")
        with patch.dict(os.environ, {"FSOS_QEMU_IMG": str(tool)}):
            self.assertEqual(vm.resolve_qemu_img(), str(tool.resolve()))

    def uefi_artifacts(self):
        vmdk = self.root / "FSOS_UEFI.vmdk"
        vmdk.write_bytes(b"fake uefi vmdk")
        art = self.root / "artifacts"
        art.mkdir()
        data = bytearray(4096)
        data[512:520] = b"EFI PART"
        data[2048:2060] = b"BOOTX64 EFI"
        (art / "uefi_disk.img").write_bytes(bytes(data))
        return vmdk, art

    def test_default_is_uefi_1920x1080(self):
        vmdk, art = self.uefi_artifacts()
        with patch.object(vm, "UEFI_VMDK", vmdk), \
                patch.object(vm, "UEFI_DISK_IMG", self.root / "missing.img"):
            code = vm.main(["prepare", "--out", str(self.out),
                            "--artifact-dir", str(art)])
        self.assertEqual(code, 0)
        config = (self.out / vm.VMX_NAME).read_text(encoding="utf-8")
        self.assertIn('firmware = "efi"', config)
        for key, value in (("svga.vramSize", "33554432"),
                           ("svga.maxWidth", "1920"),
                           ("svga.maxHeight", "1080"),
                           ("svga.autodetect", "FALSE")):
            self.assertIn(f'{key} = "{value}"', config)
        self.assertIn('displayName = "FSOS Network and Bluetooth (UEFI 1920x1080)"',
                      config)

    def test_bios_firmware_path_unchanged(self):
        result, run = self.prepare()
        config = Path(result["vmx"]).read_text(encoding="utf-8")
        self.assertIn('firmware = "bios"', config)
        self.assertEqual(result["firmware"], "bios")
        self.assertEqual(result["display_path"], "VBE")
        self.assertIn("subformat=monolithicSparse,adapter_type=ide",
                      run.call_args.args[0])

    def test_uefi_prefers_existing_vmdk(self):
        vmdk, art = self.uefi_artifacts()
        with patch.object(vm, "UEFI_VMDK", vmdk), \
                patch.object(vm, "UEFI_DISK_IMG", self.root / "missing.img"), \
                patch.object(vm.subprocess, "run") as run:
            result = vm.prepare(self.image, self.out, artifact_dir=art)
        run.assert_not_called()
        self.assertEqual(result["display_path"], "GOP")
        self.assertEqual(result["check_report"]["verdict"], "PASS")

    def test_uefi_converts_disk_image(self):
        disk = self.root / "uefi_disk.img"
        disk.write_bytes(b"\0" * 4096)

        def convert(cmd, **kwargs):
            self.assertTrue(os.path.samefile(cmd[-2], disk))
            Path(cmd[-1]).write_bytes(b"converted uefi vmdk")
            return subprocess.CompletedProcess(cmd, 0, "", "")

        art = self.root / "artifacts"
        art.mkdir()
        data = bytearray(4096)
        data[512:520] = b"EFI PART"
        data[2048:2060] = b"BOOTX64 EFI"
        (art / "uefi_disk.img").write_bytes(bytes(data))
        with patch.object(vm, "UEFI_VMDK", self.root / "missing.vmdk"), \
                patch.object(vm, "UEFI_DISK_IMG", disk), \
                patch.object(vm, "resolve_qemu_img", return_value="qemu-img"), \
                patch.object(vm.subprocess, "run", side_effect=convert) as run:
            result = vm.prepare(self.image, self.out, artifact_dir=art)
        run.assert_called_once()
        self.assertEqual(result["firmware"], "efi")

    def test_uefi_source_missing_exit_4(self):
        with patch.object(vm, "UEFI_VMDK", self.root / "missing.vmdk"), \
                patch.object(vm, "UEFI_DISK_IMG", self.root / "missing.img"):
            code = vm.main(["prepare", "--out", str(self.out), "--no-auto-pack"])
        self.assertEqual(code, 4)
        self.assertFalse((self.out / vm.VMX_NAME).exists())

    def test_auto_pack_failure_exit_1_no_vmx(self):
        with patch.object(vm, "UEFI_VMDK", self.root / "missing.vmdk"), \
                patch.object(vm, "UEFI_DISK_IMG", self.root / "missing.img"), \
                patch.object(vm, "_auto_pack",
                             side_effect=vm.AutoPackFailed("pack broke")):
            code = vm.main(["prepare", "--out", str(self.out)])
        self.assertEqual(code, 1)
        self.assertFalse((self.out / vm.VMX_NAME).exists())

    def test_display_check_failure_keeps_artifacts_but_fails(self):
        vmdk = self.root / "FSOS_UEFI.vmdk"
        vmdk.write_bytes(b"fake uefi vmdk")
        art = self.root / "artifacts"
        art.mkdir()
        with patch.object(vm, "UEFI_VMDK", vmdk), \
                patch.object(vm, "UEFI_DISK_IMG", self.root / "missing.img"):
            code = vm.main(["prepare", "--out", str(self.out),
                            "--artifact-dir", str(art)])
        self.assertEqual(code, 1)
        self.assertTrue((self.out / vm.VMX_NAME).exists())
        self.assertTrue((self.out / vm.DISK_NAME).exists())

    def test_serve_subcommand_delegates_only_when_explicit(self):
        with patch("windows_bluetooth.main", return_value=0) as serve:
            self.assertEqual(vm.main(["serve-bluetooth"]), 0)
        serve.assert_called_once_with(["serve", "--pipe", vm.DEFAULT_PIPE])


if __name__ == "__main__":
    unittest.main()

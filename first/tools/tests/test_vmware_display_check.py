#!/usr/bin/env python3
"""test_vmware_display_check.py - VMware 显示能力自检工具测试 (P0.2 / G-D1)"""
import os
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from vmware_display_check import (check, format_summary, main,
                                  parse_vmx_text, VmxError)


def vmx_text(firmware="efi", vram="33554432", max_width="1920",
             max_height="1080", disk="disk.vmdk"):
    return "\n".join([
        '.encoding = "UTF-8"',
        'config.version = "8"',
        'displayName = "FSOS Test"',
        'guestOS = "other-64"',
        f'firmware = "{firmware}"',
        f'ide0:0.fileName = "{disk}"',
        f'svga.vramSize = "{vram}"',
        f'svga.maxWidth = "{max_width}"',
        f'svga.maxHeight = "{max_height}"',
        'svga.autodetect = "FALSE"',
    ]) + "\n"


def write_uefi_image(path):
    """构造最小 uefi_disk.img: LBA1 GPT 签名 + ESP 内 BOOTX64.EFI 目录项名。"""
    data = bytearray(4096)
    data[512:520] = b"EFI PART"
    data[2048:2060] = b"BOOTX64 EFI"
    path.write_bytes(bytes(data))


class Fixture:
    def __init__(self, *, firmware="efi", **overrides):
        self.tmp = tempfile.TemporaryDirectory(prefix="fsos-vmx-")
        self.dir = pathlib.Path(self.tmp.name)
        self.vmx = self.dir / "test.vmx"
        self.vmx.write_text(vmx_text(firmware=firmware, **overrides), encoding="utf-8")
        self.disk = self.dir / "disk.vmdk"
        self.disk.write_bytes(b"KDMV" + b"\0" * 508)
        if firmware == "efi":
            write_uefi_image(self.dir / "uefi_disk.img")

    def close(self):
        self.tmp.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


class VmwareDisplayCheckTests(unittest.TestCase):

    def test_pass_fixture(self):
        with Fixture() as fx:
            report = check(fx.vmx, firmware="uefi", target=(1920, 1080))
            self.assertEqual(report["verdict"], "PASS", report)
            self.assertEqual([c["id"] for c in report["checks"]],
                             ["C1", "C2", "C3", "C4", "C5", "C6", "C7"])
            summary = format_summary(report)
            for field in ("firmware=uefi", "display=gop", "target=1920x1080",
                          "vram=33554432", "max=1920x1080", "verdict=PASS"):
                self.assertIn(field, summary)
            self.assertEqual(main([str(fx.vmx), "--firmware", "uefi"]), 0)

    def test_missing_key_fails_with_hint(self):
        text = vmx_text().replace('svga.maxWidth = "1920"\n', "")
        config = parse_vmx_text(text)
        with Fixture() as fx:
            fx.vmx.write_text(text, encoding="utf-8")
            report = check(fx.vmx, firmware="uefi")
            self.assertEqual(report["verdict"], "FAIL")
            c5 = next(c for c in report["checks"] if c["id"] == "C5")
            self.assertFalse(c5["ok"])
            self.assertIn("suggested", c5["detail"])
        self.assertNotIn("svga.maxWidth", config)

    def test_low_vram_fails(self):
        with Fixture(vram="8388608") as fx:
            report = check(fx.vmx, firmware="uefi")
            self.assertEqual(report["verdict"], "FAIL")
            c4 = next(c for c in report["checks"] if c["id"] == "C4")
            self.assertFalse(c4["ok"])
            self.assertIn("suggested", c4["detail"])

    def test_firmware_mismatch_fails(self):
        with Fixture(firmware="bios") as fx:
            (fx.dir / "image.img").write_bytes(b"\0" * 510 + b"\x55\xaa")
            report = check(fx.vmx, firmware="uefi")
            self.assertEqual(report["verdict"], "FAIL")
            c2 = next(c for c in report["checks"] if c["id"] == "C2")
            self.assertFalse(c2["ok"])
            self.assertIn("bios", c2["detail"])

    def test_bios_signature_required(self):
        with Fixture(firmware="bios") as fx:
            image = fx.dir / "image.img"
            image.write_bytes(b"\0" * 512)
            report = check(fx.vmx, firmware="bios")
            c3 = next(c for c in report["checks"] if c["id"] == "C3")
            self.assertFalse(c3["ok"])
            self.assertEqual(report["verdict"], "FAIL")

            image.write_bytes(b"\0" * 510 + b"\x55\xaa")
            report = check(fx.vmx, firmware="bios")
            c3 = next(c for c in report["checks"] if c["id"] == "C3")
            self.assertTrue(c3["ok"], report)
            self.assertEqual(report["verdict"], "PASS")

    def test_exit_code_4_when_artifact_missing(self):
        with Fixture() as fx:
            (fx.dir / "uefi_disk.img").unlink()
            report = check(fx.vmx, firmware="uefi")
            self.assertTrue(report["missing_artifact"])
            self.assertEqual(main([str(fx.vmx), "--firmware", "uefi"]), 4)

    def test_parse_tolerates_bom_and_quotes(self):
        text = '\ufeff  key1 = "value one"  \r\nkey2=bare\r\n\r\n'
        config = parse_vmx_text(text)
        self.assertEqual(config, {"key1": "value one", "key2": "bare"})
        with self.assertRaises(VmxError):
            parse_vmx_text('a = "1"\na = "2"\n')
        with self.assertRaises(VmxError):
            parse_vmx_text("not a key value pair\n")

    def test_connectivity_and_pack_templates_declare_same_svga_keys(self):
        import connectivity_vm
        import pack_uefi
        connectivity = connectivity_vm.vmx_text()
        template = pack_uefi._VMX_TEMPLATE
        for key, value in (("svga.vramSize", "33554432"),
                           ("svga.maxWidth", "1920"),
                           ("svga.maxHeight", "1080"),
                           ("svga.autodetect", "FALSE")):
            self.assertIn(f'{key} = "{value}"', connectivity)
            self.assertIn(f'{key} = "{value}"', template)

    def test_template_keys_are_additive_only(self):
        """原有键值逐项不变; 只新增 4 个 svga.* 键, firmware/displayName 允许变化。"""
        import connectivity_vm
        baseline = baseline_keys()
        current = parse_vmx_text(connectivity_vm.vmx_text())
        added = set(current) - set(baseline)
        self.assertEqual(added, {"svga.vramSize", "svga.maxWidth",
                                 "svga.maxHeight", "svga.autodetect"})
        for key, value in baseline.items():
            if key in ("firmware", "displayName"):
                continue
            self.assertEqual(current[key], value, key)


def baseline_keys():
    """P0.1 冻结的 connectivity VMX 键值 (sha256 7fdcf8fc...)。"""
    path = ROOT / "build" / "gates" / "P0" / "connectivity-vmx-baseline.vmx"
    if path.is_file():
        return parse_vmx_text(path.read_text(encoding="utf-8"))
    # 冻结哈希对应的键值集合, 仅用于"只增键"比对。
    return {
        ".encoding": "UTF-8", "config.version": "8", "virtualHW.version": "10",
        "virtualHW.productCompatibility": "hosted",
        "displayName": "FSOS Network and Bluetooth",
        "guestOS": "other-64", "firmware": "bios", "memsize": "1024", "numvcpus": "1",
        "floppy0.present": "FALSE", "ide0:0.present": "TRUE",
        "ide0:0.fileName": "FSOS-connectivity.vmdk", "ide0:0.deviceType": "disk",
        "ide0:0.mode": "persistent", "ide0:0.startConnected": "TRUE",
        "bios.bootOrder": "hdd", "ethernet0.present": "TRUE",
        "ethernet0.connectionType": "nat", "ethernet0.virtualDev": "e1000",
        "ethernet0.addressType": "generated", "ethernet0.startConnected": "TRUE",
        "ethernet0.wakeOnPcktRcv": "FALSE", "usb.present": "FALSE",
        "ehci.present": "FALSE", "usb_xhci.present": "FALSE", "sound.present": "FALSE",
        "serial0.present": "TRUE", "serial0.fileType": "file",
        "serial0.fileName": "vmware-serial.log", "serial0.startConnected": "TRUE",
        "serial0.yieldOnMsrRead": "FALSE", "answer.msg.serial.file.open": "Append",
        "serial1.present": "FALSE",
    }


if __name__ == "__main__":
    unittest.main()
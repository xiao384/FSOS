"""UEFI raw BusyBox payloads must coexist with boot files in the FAT32 ESP."""
import contextlib
import io
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import make_uefi_disk as disk
import pack_uefi

try:
    from pyfatfs.PyFatFS import PyFatFS
except ImportError:
    PyFatFS = None


def elf_payload(size=1024 * 1024 + 13):
    data = bytearray(b"B" * size)
    data[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<HHI", data, 16, 3, 62, 1)
    struct.pack_into("<H", data, 52, 64)
    return bytes(data)


class BusyBoxLayoutTests(unittest.TestCase):
    def test_header_and_payload_ranges_follow_layout_h(self):
        layout = SimpleNamespace(**disk._LAYOUT.as_dict())
        layout.LBA_BIGBIN_HDR += 100
        layout.LBA_BIGBIN += 100
        self.assertEqual(disk.busybox_regions(elf_payload(513), layout), [
            ("BusyBox header", layout.LBA_BIGBIN_HDR, layout.LBA_BIGBIN_HDR),
            ("BusyBox payload", layout.LBA_BIGBIN, layout.LBA_BIGBIN + 1)])

    def test_overlaps_and_disk_bounds_fail_before_image_allocation(self):
        payload = elf_payload(513)
        cases = [
            ({"LBA_BIGBIN_HDR": disk._LAYOUT.LBA_BIGBIN}, "overlap"),
            ({"LBA_BIGBIN_HDR": disk.PERSIST_LBA_START}, "persistence"),
            ({"LBA_BIGBIN": disk.PERSIST_LBA_END,
              "LBA_BIGBIN_HDR": disk.PERSIST_LBA_START - 1}, "persistence"),
            ({"LBA_CHROME_MANIFEST": disk._LAYOUT.LBA_BIGBIN + 1}, "Chrome"),
            ({"LBA_BIGBIN": disk.ESP_START + disk.ESP_SECTORS - 1}, "outside"),
            ({"DISK_SECTORS": disk._LAYOUT.LBA_BIGBIN + 34}, "GPT"),
        ]
        for changes, error in cases:
            with self.subTest(changes=changes):
                layout = SimpleNamespace(**(disk._LAYOUT.as_dict() | changes))
                with self.assertRaisesRegex(ValueError, error):
                    disk.busybox_regions(payload, layout)

    def test_invalid_elf_and_truncated_resource_are_rejected(self):
        for payload in (b"", b"not ELF" * 20, elf_payload()[:63]):
            with self.subTest(size=len(payload)):
                with self.assertRaises(ValueError):
                    disk.busybox_regions(payload)
        bad = bytearray(elf_payload(64))
        bad[18] = 3  # i386 is not x86-64
        with self.assertRaisesRegex(ValueError, "x86-64 ELF"):
            disk.busybox_regions(bad)

    def test_missing_default_resource_is_explicit_and_override_must_exist(self):
        with tempfile.TemporaryDirectory() as tmp:
            with patch.object(disk, "__file__", str(Path(tmp) / "make_uefi_disk.py")), \
                    contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertIsNone(disk.load_busybox())
            self.assertIn("not vendored (skip", output.getvalue())
            self.assertIn("Linux shell unavailable", output.getvalue())
            with self.assertRaises(FileNotFoundError):
                disk.load_busybox(str(Path(tmp) / "missing.elf"))

    def test_vendored_default_resource_is_loaded(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "vendor").mkdir()
            payload = elf_payload(777)
            (root / "vendor" / "busybox.x86_64").write_bytes(payload)
            with patch.object(disk, "__file__", str(root / "make_uefi_disk.py")):
                self.assertEqual(disk.load_busybox(), payload)

    def test_cli_rejects_bad_payload_without_overwriting_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ("kernel.bin", "BOOTX64.EFI", "bad.elf"):
                (root / name).write_bytes(b"invalid payload")
            output = root / "existing.img"
            output.write_bytes(b"preserve existing image")
            result = subprocess.run([
                sys.executable, "-B", disk.__file__,
                "--kernel", str(root / "kernel.bin"), "--efi", str(root / "BOOTX64.EFI"),
                "--busybox", str(root / "bad.elf"), "--out", str(output)],
                capture_output=True, text=True, timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("BusyBox", result.stderr)
            self.assertEqual(output.read_bytes(), b"preserve existing image")

    def test_pack_wrapper_preserves_missing_payload_notice(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "kernel_clean.bin").write_bytes(b"kernel")
            (root / "uefi_disk.img").write_bytes(b"disk")
            notice = "busybox.x86_64 not vendored (skip); Linux shell unavailable\n"
            result = SimpleNamespace(returncode=0, stdout=notice, stderr="")
            with patch.object(pack_uefi.subprocess, "run", return_value=result), \
                    contextlib.redirect_stdout(io.StringIO()) as output:
                pack_uefi._make_uefi_disk(tmp, tmp, "BOOTX64.EFI")
            self.assertIn(notice, output.getvalue())

    def test_partial_raw_sectors_reserve_whole_clusters_in_both_fats(self):
        # Small synthetic geometry exercises multi-sector clusters independently
        # of pyfatfs's current choice of one sector per cluster for the real ESP.
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "fat.img"
            volume = bytearray(128 * disk.SECTOR)
            struct.pack_into("<H", volume, 11, disk.SECTOR)
            volume[13] = 8
            struct.pack_into("<H", volume, 14, 1)
            volume[16] = 2
            struct.pack_into("<I", volume, 32, 128)
            struct.pack_into("<I", volume, 36, 1)
            path.write_bytes(volume)
            first = disk.ESP_START + 3 + 7
            self.assertEqual(disk.reserve_raw_clusters(path, [("payload", first, first + 1)]), 2)
            data = path.read_bytes()
            for fat_lba in (1, 2):
                for cluster in (2, 3):
                    self.assertEqual(struct.unpack_from("<I", data, fat_lba * 512 + cluster * 4)[0],
                                     0x0ffffff7)
            for first, last in ((disk.ESP_START, disk.ESP_START),
                                (disk.ESP_START + 128, disk.ESP_START + 128)):
                with self.assertRaisesRegex(ValueError, "FAT"):
                    disk.reserve_raw_clusters(path, [("payload", first, last)])
            # An allocated root or file cluster must never be patched silently.
            damaged = bytearray(data)
            struct.pack_into("<I", damaged, 512 + 2 * 4, 0x0fffffff)
            path.write_bytes(damaged)
            with self.assertRaisesRegex(ValueError, "allocated FAT cluster"):
                disk.reserve_raw_clusters(path, [("payload", disk.ESP_START + 3,
                                                  disk.ESP_START + 3)])
            self.assertEqual(path.read_bytes(), damaged)


@unittest.skipIf(PyFatFS is None, "pyfatfs/fs required for real FAT image regression")
class RealUEFIBusyBoxImageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.payload = elf_payload()
        cls.efi = b"UEFI-content\x00" * 2000
        # Force allocation across both persistence and BusyBox raw LBA windows.
        cls.kernel = bytes(range(256)) * (8 * 1024 * 1024 // 256)
        cls.esp = disk.build_fat32(cls.efi, cls.kernel, cls.payload)
        cls.esp_path = Path(cls.temp.name) / "esp.img"
        cls.esp_path.write_bytes(cls.esp)
        cls.image_path = Path(cls.temp.name) / "uefi.img"
        sectors = disk.ESP_START + disk.ESP_SECTORS + 34
        with cls.image_path.open("wb") as image:
            image.truncate(sectors * disk.SECTOR)
            disk.build_gpt(sectors, cls.esp, image)

    def test_gpt_disk_contains_exact_fsbi_payload_and_zero_sector_padding(self):
        with self.image_path.open("rb") as image:
            image.seek(disk._LAYOUT.LBA_BIGBIN_HDR * disk.SECTOR)
            self.assertEqual(image.read(512),
                             struct.pack("<4sI", b"FSBI", len(self.payload)).ljust(512, b"\0"))
            image.seek(disk._LAYOUT.LBA_BIGBIN * disk.SECTOR)
            self.assertEqual(image.read(len(self.payload)), self.payload)
            self.assertEqual(image.read(-len(self.payload) % 512), bytes(-len(self.payload) % 512))
            image.seek(512)
            self.assertEqual(image.read(8), b"EFI PART")

    def test_boot_files_remain_exact_after_raw_injection(self):
        with PyFatFS(str(self.esp_path), read_only=True) as fs:
            self.assertEqual(fs.readbytes("EFI/BOOT/BOOTX64.EFI"), self.efi)
            self.assertEqual(fs.readbytes("KERNEL.BIN"), self.kernel)

    def test_every_reserved_cluster_stays_bad_in_both_fats(self):
        reserved = struct.unpack_from("<H", self.esp, 14)[0]
        copies = self.esp[16]
        fat_sectors = struct.unpack_from("<I", self.esp, 36)[0]
        spc = self.esp[13]
        first_data = reserved + copies * fat_sectors
        ranges = disk.busybox_regions(self.payload) + [
            ("persistence", disk.PERSIST_LBA_START, disk.PERSIST_LBA_END)]
        for _, first, last in ranges:
            first_cluster = 2 + (first - disk.ESP_START - first_data) // spc
            last_cluster = 2 + (last - disk.ESP_START - first_data) // spc
            for copy in range(copies):
                base = (reserved + copy * fat_sectors) * 512
                for cluster in range(first_cluster, last_cluster + 1):
                    self.assertEqual(struct.unpack_from("<I", self.esp, base + cluster * 4)[0] & 0x0fffffff,
                                     0x0ffffff7, (copy, cluster))


if __name__ == "__main__":
    unittest.main()

"""chrome_browser_complete T1.11: Chrome 资产清单与构建期注入测试."""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from chrome_assets import (load_manifest, validate, inject, ChromeAssetError,
                           LBA_CHROME_MANIFEST, LBA_CHROME_BLOB_BASE,
                           SECTOR_BYTES, CHROME_ENTRY_BYTES)


class TestChromeAssets(unittest.TestCase):

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="chrome-assets-")
        self.assets = os.path.join(self.tmp, "chrome")
        os.makedirs(self.assets)

    def _write_asset(self, rel, data):
        fp = os.path.join(self.assets, rel)
        os.makedirs(os.path.dirname(fp), exist_ok=True)
        with open(fp, "wb") as f:
            f.write(data)
        return fp

    def _make_image(self, sectors=65536):
        img = os.path.join(self.tmp, "image.img")
        with open(img, "wb") as f:
            f.truncate(sectors * SECTOR_BYTES)
        return img

    def test_manifest_missing_file_returns_none(self):
        self.assertIsNone(load_manifest(os.path.join(self.tmp, "nope.json")))

    def test_validate_all_zero_sizes_is_unusable(self):
        manifest = {"files": [{"path": "/opt/chrome/chrome", "size": 0}]}
        usable, missing = validate(manifest, self.assets)
        self.assertFalse(usable)
        self.assertEqual(missing, ["/opt/chrome/chrome"])

    def test_validate_present_file_usable(self):
        self._write_asset("opt/chrome/chrome", b"x" * 128)
        manifest = {"files": [{"path": "/opt/chrome/chrome", "size": 128}]}
        usable, missing = validate(manifest, self.assets)
        self.assertTrue(usable)
        self.assertEqual(missing, [])

    def test_validate_missing_declared_file(self):
        manifest = {"files": [{"path": "/opt/chrome/chrome", "size": 4096}]}
        usable, missing = validate(manifest, self.assets)
        self.assertFalse(usable)
        self.assertIn("/opt/chrome/chrome", missing)

    def test_validate_empty_manifest_unusable(self):
        self.assertEqual(validate(None, self.assets), (False, []))
        self.assertEqual(validate({"files": []}, self.assets), (False, []))

    def test_inject_writes_manifest_header_and_entry(self):
        self._write_asset("opt/chrome/chrome", b"A" * 1024)
        manifest = {"files": [{"path": "/opt/chrome/chrome", "size": 1024}]}
        img = self._make_image()
        n_inj, n_skip = inject(img, manifest, self.assets, 65536)
        self.assertEqual(n_inj, 1)
        self.assertEqual(n_skip, 0)
        with open(img, "rb") as f:
            f.seek(LBA_CHROME_MANIFEST * SECTOR_BYTES)
            hdr = f.read(SECTOR_BYTES)
        self.assertEqual(hdr[:4], b"FSCH")
        count = struct.unpack("<I", hdr[4:8])[0]
        self.assertEqual(count, 1)
        with open(img, "rb") as f:
            f.seek((LBA_CHROME_MANIFEST + 1) * SECTOR_BYTES)
            entry = f.read(CHROME_ENTRY_BYTES)
        name = entry[:256].split(b"\x00")[0].decode()
        self.assertEqual(name, "/opt/chrome/chrome")
        size, lba, _check = struct.unpack("<QII", entry[256:272])
        self.assertEqual(size, 1024)
        self.assertEqual(lba, LBA_CHROME_BLOB_BASE)
        with open(img, "rb") as f:
            f.seek(lba * SECTOR_BYTES)
            data = f.read(1024)
        self.assertEqual(data, b"A" * 1024)

    def test_inject_skips_zero_size(self):
        self._write_asset("opt/chrome/chrome", b"A" * 1024)
        manifest = {"files": [
            {"path": "/opt/chrome/chrome", "size": 1024},
            {"path": "/lib/libc.so.6", "size": 0},
        ]}
        img = self._make_image()
        n_inj, n_skip = inject(img, manifest, self.assets, 65536)
        self.assertEqual(n_inj, 1)
        self.assertEqual(n_skip, 1)

    def test_inject_overflow_raises(self):
        self._write_asset("opt/chrome/chrome", b"A" * 4096)
        manifest = {"files": [{"path": "/opt/chrome/chrome", "size": 4096}]}
        img = self._make_image(sectors=100)          # 镜像太小, 装不下
        with self.assertRaises(ChromeAssetError):
            inject(img, manifest, self.assets, 100)

    def test_inject_multi_files_sequential_lba(self):
        self._write_asset("opt/chrome/chrome", b"A" * 1024)
        self._write_asset("lib/libc.so.6", b"B" * 2048)
        manifest = {"files": [
            {"path": "/opt/chrome/chrome", "size": 1024},
            {"path": "/lib/libc.so.6", "size": 2048},
        ]}
        img = self._make_image()
        n_inj, _ = inject(img, manifest, self.assets, 65536)
        self.assertEqual(n_inj, 2)
        with open(img, "rb") as f:
            f.seek((LBA_CHROME_MANIFEST + 1) * SECTOR_BYTES + CHROME_ENTRY_BYTES)
            entry = f.read(CHROME_ENTRY_BYTES)
        _, lba2, _ = struct.unpack("<QII", entry[256:272])
        self.assertEqual(lba2, LBA_CHROME_BLOB_BASE + 2)   # 1024 bytes = 2 sectors

    def test_inject_missing_file_skipped(self):
        manifest = {"files": [{"path": "/opt/chrome/chrome", "size": 4096}]}
        img = self._make_image()
        n_inj, n_skip = inject(img, manifest, self.assets, 65536)
        self.assertEqual(n_inj, 0)
        self.assertEqual(n_skip, 1)


if __name__ == "__main__":
    unittest.main()
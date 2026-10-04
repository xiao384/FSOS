"""Portable lifecycle, update data preservation and failure isolation."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import host_install as hi

LAYOUT = dict(DISK_SECTORS=64, LBA_USER_SB=8, LBA_MOD_CINT=40,
              LBA_MOD_JVM=48, MOD_REGION_SECTORS=8)


class HostInstallTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.root = self.base / "space 中文" / "FSOS"
        self.image = self.base / "new.img"
        self.make_image(65)

    def make_image(self, value):
        data = bytearray([value] * (64 * 512))
        data[510:512] = b"\x55\xaa"
        self.image.write_bytes(data)

    def active(self):
        return self.root / hi.read_manifest(self.root)["current"]

    def test_platform_locations(self):
        self.assertEqual(hi.default_prefix("Windows", {"LOCALAPPDATA": "C:/Local"}, "/home"), Path("C:/Local/FSOS"))
        self.assertEqual(hi.default_prefix("Darwin", {}, "/home/me"), Path("/home/me/Library/Application Support/FSOS"))
        self.assertEqual(hi.default_prefix("Linux", {"XDG_DATA_HOME": "/data"}, "/home"), Path("/data/fsos"))

    def test_update_keeps_all_user_bytes_and_rollback(self):
        hi.install(self.root, self.image, LAYOUT)
        original = bytearray(self.active().read_bytes())
        original[8*512:40*512] = b"\x00" * (32*512)
        original[6000:6006] = b"secret"
        self.active().write_bytes(original)
        self.make_image(66)
        hi.install(self.root, self.image, LAYOUT, update=True)
        updated = self.active().read_bytes()
        self.assertEqual(updated[8*512:40*512], original[8*512:40*512])
        self.assertEqual(updated[40*512:], self.image.read_bytes()[40*512:])
        self.assertEqual(updated[:510], b"B"*510)
        hi.rollback(self.root)
        self.assertEqual(self.active().read_bytes(), original)

    def test_failed_update_does_not_change_active_image(self):
        hi.install(self.root, self.image, LAYOUT)
        before = (self.root / hi.MANIFEST).read_bytes()
        with mock.patch.object(hi, "atomic_json", side_effect=OSError("disk full")):
            with self.assertRaises(OSError):
                hi.install(self.root, self.image, LAYOUT, update=True)
        self.assertEqual((self.root / hi.MANIFEST).read_bytes(), before)
        self.assertEqual(len(list(self.root.glob("disk-*.img"))), 1)
        self.assertFalse((self.root / ".fsos-lock").exists())

    def test_uninstall_keeps_data_reinstall_restores_then_purge(self):
        hi.install(self.root, self.image, LAYOUT)
        before = self.active().read_bytes()
        hi.uninstall(self.root)
        self.assertEqual((self.root / "user-data.img").read_bytes(), before)
        self.make_image(67)
        hi.install(self.root, self.image, LAYOUT)
        self.assertEqual(self.active().read_bytes()[8*512:40*512], before[8*512:40*512])
        unrelated = self.root / "my-notes.txt"
        unrelated.write_text("keep")
        hi.uninstall(self.root, purge=True)
        self.assertEqual(unrelated.read_text(), "keep")
        self.assertEqual(list(self.root.iterdir()), [unrelated])

    def test_lock_layout_and_path_escape_are_rejected(self):
        hi.install(self.root, self.image, LAYOUT)
        with hi.locked(self.root):
            with self.assertRaises(RuntimeError):
                hi.uninstall(self.root, purge=True)
        with self.assertRaises(ValueError):
            hi.install(self.root, self.image, dict(LAYOUT, LBA_USER_SB=7), update=True)
        manifest = hi.read_manifest(self.root)
        manifest["current"] = "../new.img"
        (self.root / hi.MANIFEST).write_text(json.dumps(manifest))
        with self.assertRaises(ValueError):
            hi.uninstall(self.root, purge=True)
        self.assertTrue(self.image.is_file())

    def test_missing_active_image_is_not_silently_reinitialized(self):
        hi.install(self.root, self.image, LAYOUT)
        self.active().unlink()
        with self.assertRaises(ValueError):
            hi.install(self.root, self.image, LAYOUT, update=True)

    def test_run_uses_argument_vector_and_holds_lock(self):
        hi.install(self.root, self.image, LAYOUT)
        def invoke(argv):
            self.assertTrue((self.root / ".fsos-lock").exists())
            self.assertEqual(argv[0], "QEMU with spaces")
            self.assertIn("-snapshot", argv)
            return 0
        with mock.patch.object(hi.subprocess, "call", side_effect=invoke):
            self.assertEqual(hi.run(self.root, snapshot=True, qemu="QEMU with spaces"), 0)


if __name__ == "__main__":
    unittest.main()

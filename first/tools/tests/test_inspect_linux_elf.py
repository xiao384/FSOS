import io
from pathlib import Path
import struct
import sys
import tarfile
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from inspect_linux_elf import ElfError, closure, input_bytes, inspect


def fixture(needed=b"libexample.so\0"):
    image = bytearray(1024)
    struct.pack_into("<16sHHIQQQIHHHHHH", image, 0,
                     b"\x7fELF\x02\x01\x01" + bytes(9), 3, 62, 1,
                     0x400300, 64, 0, 0, 64, 56, 2, 0, 0, 0)
    struct.pack_into("<IIQQQQQQ", image, 64, 1, 5, 0, 0x400000, 0,
                     len(image), len(image), 4096)
    struct.pack_into("<IIQQQQQQ", image, 120, 2, 6, 256, 0x400100, 0, 64, 64, 8)
    for i, pair in enumerate(((5, 0x400200), (10, len(needed)), (1, 0), (0, 0))):
        struct.pack_into("<qQ", image, 256 + i * 16, *pair)
    image[512:512 + len(needed)] = needed
    return image


class ElfInspectionTests(unittest.TestCase):
    def test_reads_without_section_headers_or_execution(self):
        info = inspect(fixture())
        self.assertEqual(info["needed"], ["libexample.so"])
        self.assertEqual(info["architecture"], "x86_64")
        self.assertEqual(info["type"], "ET_DYN")
        self.assertEqual(len(info["sha256"]), 64)

    def test_rejects_truncated_headers_and_wrong_architecture(self):
        for size in (0, 7, 63, 127):
            with self.subTest(size=size), self.assertRaises(ElfError):
                inspect(fixture()[:size])
        image = fixture()
        struct.pack_into("<H", image, 18, 183)
        with self.assertRaises(ElfError):
            inspect(image)

    def test_rejects_unmapped_string_tables_and_unterminated_strings(self):
        image = fixture()
        struct.pack_into("<Q", image, 264, 0xDEADBEEF)
        with self.assertRaises(ElfError):
            inspect(image)
        with self.assertRaises(ElfError):
            inspect(fixture(b"bad-no-nul"))

    def test_requires_dynamic_terminator_and_bounded_segments(self):
        image = fixture()
        struct.pack_into("<qQ", image, 304, 1, 0)
        with self.assertRaises(ElfError):
            inspect(image)
        image = fixture()
        struct.pack_into("<Q", image, 64 + 32, 2048)
        with self.assertRaises(ElfError):
            inspect(image)

    def test_dependency_closure_handles_cycles_and_missing_files(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "lib").mkdir()
            (root / "lib/libexample.so").write_bytes(fixture(b"libchild.so\0"))
            result = closure(inspect(fixture()), root, ["/lib"])
            self.assertEqual(result["missing"], ["libchild.so"])
            (root / "lib/libchild.so").write_bytes(fixture())
            result = closure(inspect(fixture()), root, ["/lib"])
            self.assertEqual(result["missing"], [])
            self.assertEqual(len(result["files"]), 2)

    def test_dependency_paths_cannot_escape_sysroot(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(ElfError):
                closure(inspect(fixture(b"/../secret\0")), Path(folder), ["/lib"])

    def test_debian_member_is_read_without_extracting_paths(self):
        tar_data = io.BytesIO()
        with tarfile.open(fileobj=tar_data, mode="w:xz") as archive:
            entry = tarfile.TarInfo("./usr/bin/ssh")
            payload = bytes(fixture())
            entry.size = len(payload)
            archive.addfile(entry, io.BytesIO(payload))
        payload = tar_data.getvalue()
        header = ("data.tar.xz/".ljust(16) + "0".ljust(12) + "0".ljust(6) +
                  "0".ljust(6) + "100644".ljust(8) + str(len(payload)).ljust(10) + "`\n")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "probe.deb"
            path.write_bytes(b"!<arch>\n" + header.encode() + payload)
            self.assertEqual(input_bytes(path, "/usr/bin/ssh"), bytes(fixture()))
            self.assertEqual(list(Path(folder).iterdir()), [path])
            with self.assertRaises(ElfError):
                input_bytes(path, "missing")


if __name__ == "__main__":
    unittest.main()

"""Exercise fixture copying and protection of the original disk image."""
import pathlib
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from runtime_probe import fixture


class RuntimeFixtureTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = pathlib.Path(temporary.name)
        self.source = self.root / 'source.img'
        self.original = b'original disk image\x00\xff' * 100
        self.source.write_bytes(self.original)

    def assert_same_file_rejected(self, target):
        with self.assertRaisesRegex(ValueError, 'different files'):
            fixture(self.source, target)
        self.assertEqual(self.source.read_bytes(), self.original)
        self.assertEqual(pathlib.Path(target).read_bytes(), self.original)

    def test_same_path_preserves_original_bytes(self):
        self.assert_same_file_rejected(str(self.source))

    def test_hard_link_preserves_original_bytes(self):
        target = self.root / 'hard-link.img'
        target.hardlink_to(self.source)
        self.assert_same_file_rejected(target)

    def test_symbolic_link_preserves_original_bytes(self):
        target = self.root / 'symbolic-link.img'
        try:
            target.symlink_to(self.source)
        except (OSError, NotImplementedError) as exc:
            self.skipTest(f'Cannot create symbolic links on this host: {exc}')
        self.assert_same_file_rejected(target)

    def test_copy_preserves_source_and_writes_fixture_configuration(self):
        image_size = 16 * 1024 * 1024
        original = bytes(range(256)) * ((image_size // 256) + 4)
        self.source.write_bytes(original)
        target = self.root / 'test-only.img'
        target.write_bytes(b'previous fixture')

        self.assertEqual(fixture(self.source, target, 800, 600), target)
        self.assertEqual(self.source.read_bytes(), original)
        copied = target.read_bytes()
        self.assertEqual(len(copied), image_size)
        config_offset = 7020 * 512
        self.assertEqual(copied[:config_offset], original[:config_offset])
        self.assertEqual(copied[config_offset + 512:],
                         original[config_offset + 512:image_size])
        expected_config = bytearray(512)
        struct.pack_into('<I', expected_config, 0, 0x50434653)
        struct.pack_into('<HHB', expected_config, 26, 800, 600, 32)
        expected_config[32:36] = bytes((0xA1, 0, 0, 0))
        self.assertEqual(copied[config_offset:config_offset + 512], expected_config)


if __name__ == '__main__':
    unittest.main()

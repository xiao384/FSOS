import pathlib
import sys
import tempfile
import types
import unittest
import struct
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from kernel_build import SectionLog, step_assemble_image, BuildError
from patch_mod import patch_module


class Layout(dict):
    # 必须对缺失键抛 AttributeError, 而不是 dict.__getitem__ 的 KeyError:
    # 生产代码用 getattr(layout, "LBA_BIGBIN_HDR", 9300) 取"可选"字段, 而
    # getattr 只吞 AttributeError —— KeyError 会直接冒泡, 让默认值失效。
    def __getattr__(self, name):
        try:
            return self[name]
        except KeyError:
            raise AttributeError(name)


class TestImageModulePayload(unittest.TestCase):
    def test_module_header_patching_preserves_abi_and_entry(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "CINT.MOD"
            header = struct.pack("<Q6I", 0x4f534d31, 2, 32, 0, 0, 0, 0)
            payload = b"actual-code-payload"
            path.write_bytes(header + payload)
            patch_module(path)
            magic, abi, entry, size, crc, flags, reserved = struct.unpack("<Q6I", path.read_bytes()[:32])
            self.assertEqual((magic, abi, entry, size), (0x4f534d31, 2, 32, 32 + len(payload)))
            self.assertEqual(crc, zlib.crc32(payload) & 0xffffffff)

    def test_stale_module_files_are_not_packaged(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            files = {"kernel.bin": b"kernel", "boot.bin": b"boot", "loader.bin": b"loader",
                     "CINT.MOD": b"C-module-payload", "JVM.MOD": b"Java-module-payload"}
            for name, data in files.items():
                (root / name).write_bytes(data)
            # 镜像必须装得下 vendor/busybox.x86_64: step_assemble_image 在存在该文件时
            # 会把它写到 LBA_BIGBIN (默认 9312) 之后, 装不下就抛 bigbin_overflow。
            # 这里按实际体积算出足量容量, 而不是写死一个可能过期的常数。
            big = pathlib.Path(__file__).resolve().parents[1] / "vendor" / "busybox.x86_64"
            big_sectors = (big.stat().st_size + 511) // 512 if big.is_file() else 0
            layout = Layout(DISK_SECTORS=max(64, 9312 + big_sectors + 16),
                            LBA_USER_SB=20, LBA_USER_REC=21,
                            LBA_FS_DIR=24, LBA_FS_DATA=32, LBA_SYSCONF=28,
                            LBA_MOD_CINT=40, LBA_MOD_JVM=50)
            context = types.SimpleNamespace(output_dir=directory, loader_sectors=8)
            image, _, _ = step_assemble_image(
                context, SectionLog(None), layout, root / "kernel.bin",
                root / "boot.bin", root / "loader.bin")
            payload = pathlib.Path(image).read_bytes()
            for key, lba in (("CINT.MOD", 40), ("JVM.MOD", 50)):
                self.assertEqual(payload[lba * 512:lba * 512 + len(files[key])], bytes(len(files[key])))
                self.assertEqual((root / key).read_bytes(), files[key])
            with self.assertRaisesRegex(BuildError, "embedded_runtimes_removed"):
                step_assemble_image(context, SectionLog(None), layout,
                                    root / "kernel.bin", root / "boot.bin", root / "loader.bin",
                                    {"CINT": root / "CINT.MOD"})

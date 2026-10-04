"""Patch module size/body CRC while preserving the compiled ABI and entry."""
import struct
import sys
import zlib
from pathlib import Path


def crc32(data):
    return zlib.crc32(data) & 0xffffffff


def patch_module(path):
    blob = bytearray(Path(path).read_bytes())
    if len(blob) < 32 or struct.unpack_from("<Q", blob)[0] != 0x4f534d31:
        raise ValueError("Invalid module header: " + str(path))
    entry = struct.unpack_from("<I", blob, 12)[0]
    if not 32 <= entry < len(blob):
        raise ValueError("Module entry outside payload")
    struct.pack_into("<II", blob, 16, len(blob), crc32(blob[32:]))
    Path(path).write_bytes(blob)


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: patch_mod.py <module> [...]")
    for path in sys.argv[1:]:
        patch_module(path)
        print("patched", path)


if __name__ == "__main__":
    main()

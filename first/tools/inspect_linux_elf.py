#!/usr/bin/env python3
"""Offline x86-64 ELF inventory. Never runs the input binary or invokes ldd.

Accepts an ELF or a regular file within a .deb. --sysroot checks transitive
DT_NEEDED/PT_INTERP presence in explicitly supplied library directories. This is
an asset check, not proof of Linux ABI, symbol-version or graphics compatibility.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import struct
import sys
import tarfile

MAX_FILE = 256 * 1024 * 1024
DEFAULT_DIRS = ("/lib/x86_64-linux-gnu", "/usr/lib/x86_64-linux-gnu",
                "/lib64", "/lib", "/usr/lib")


class ElfError(ValueError):
    pass


def checked(data, offset, size):
    if offset < 0 or size < 0 or offset > len(data) or size > len(data) - offset:
        raise ElfError("ELF range extends outside the file")
    return data[offset:offset + size]


def input_bytes(path, member=None):
    if path.stat().st_size > MAX_FILE:
        raise ElfError("input exceeds 256 MiB limit")
    data = path.read_bytes()
    if member is None:
        return data
    if not data.startswith(b"!<arch>\n"):
        raise ElfError("--member requires a Debian ar archive")
    offset = 8
    while offset < len(data):
        hdr = checked(data, offset, 60)
        if hdr[58:] != b"`\n":
            raise ElfError("invalid ar header")
        try:
            size = int(hdr[48:58])
            name = hdr[:16].decode("ascii").rstrip(" / ")
        except ValueError as exc:
            raise ElfError("invalid ar member") from exc
        payload = checked(data, offset + 60, size)
        offset += 60 + size + (size & 1)
        if not name.startswith("data.tar"):
            continue
        wanted = member.removeprefix("./").lstrip("/")
        with tarfile.open(fileobj=io.BytesIO(payload), mode="r|*") as archive:
            for entry in archive:
                if entry.name.removeprefix("./").lstrip("/") != wanted:
                    continue
                if not entry.isfile() or entry.size > MAX_FILE:
                    raise ElfError("archive member is not a bounded regular file")
                return archive.extractfile(entry).read()
        raise ElfError("member not found: " + wanted)
    raise ElfError("Debian data.tar member not found")


def inspect(data):
    hdr = checked(data, 0, 64)
    if hdr[:7] != b"\x7fELF\x02\x01\x01":
        raise ElfError("expected a 64-bit little-endian ELF version 1")
    (_, kind, machine, version, entry, phoff, _, _, ehsize, phsize,
     phcount, _, _, _) = struct.unpack("<16sHHIQQQIHHHHHH", hdr)
    if machine != 62 or version != 1 or kind not in (2, 3):
        raise ElfError("expected an x86-64 executable or shared object")
    if ehsize != 64 or phsize != 56 or not 0 < phcount <= 4096:
        raise ElfError("invalid or unsupported program header table")
    checked(data, phoff, phcount * phsize)
    segments = [struct.unpack("<IIQQQQQQ", checked(data, phoff + i * 56, 56))
                for i in range(phcount)]
    for p in segments:
        checked(data, p[2], p[5])
        if p[0] == 1 and p[5] > p[6]:
            raise ElfError("PT_LOAD filesz exceeds memsz")

    def vaddr(address, size=1):
        for p in segments:
            if p[0] == 1 and address >= p[3] and address - p[3] <= p[5]:
                delta = address - p[3]
                if size <= p[5] - delta:
                    return p[2] + delta
        raise ElfError("dynamic address is not backed by a file segment")

    tags = {}
    interpreter = None
    for p in segments:
        if p[0] == 3:
            raw = checked(data, p[2], p[5])
            if not raw or raw[-1] != 0 or b"\0" in raw[:-1]:
                raise ElfError("invalid PT_INTERP string")
            interpreter = raw[:-1].decode("utf-8", errors="strict")
        if p[0] == 2:
            if p[5] % 16:
                raise ElfError("invalid PT_DYNAMIC length")
            for off in range(p[2], p[2] + p[5], 16):
                key, val = struct.unpack("<qQ", checked(data, off, 16))
                if key == 0:
                    break
                tags.setdefault(key, []).append(val)
            else:
                raise ElfError("PT_DYNAMIC has no DT_NULL terminator")

    def tag(key, default=0):
        return tags.get(key, [default])[0]

    strings = checked(data, vaddr(tag(5), tag(10)), tag(10)) if 5 in tags else b""

    def string(index):
        if index >= len(strings):
            raise ElfError("dynamic string index is out of range")
        end = strings.find(b"\0", index)
        if end < 0:
            raise ElfError("unterminated dynamic string")
        return strings[index:end].decode("utf-8", errors="strict")

    required_versions = {}
    if 0x6FFFFFFE in tags:
        address = tag(0x6FFFFFFE)
        count = tag(0x6FFFFFFF)
        if not 0 < count <= 4096:
            raise ElfError("invalid DT_VERNEEDNUM")
        for i in range(count):
            version, cnt, filename, aux, nxt = struct.unpack(
                "<HHIII", checked(data, vaddr(address, 16), 16))
            if version != 1 or cnt > 4096:
                raise ElfError("invalid version requirement")
            versions = required_versions.setdefault(string(filename), [])
            auxaddr = address + aux
            for j in range(cnt):
                _, _, _, name, anext = struct.unpack(
                    "<IHHII", checked(data, vaddr(auxaddr, 16), 16))
                versions.append(string(name))
                if j + 1 < cnt and not anext:
                    raise ElfError("truncated version requirement chain")
                auxaddr += anext
            if i + 1 < count and not nxt:
                raise ElfError("truncated DT_VERNEED chain")
            address += nxt

    relocation_types = set()
    tables = []
    for addr_tag, size_tag, ent_tag, default in ((7, 8, 9, 24), (17, 18, 19, 16)):
        if addr_tag in tags:
            tables.append((tag(addr_tag), tag(size_tag), tag(ent_tag, default), default))
    if 23 in tags:
        if tag(20) not in (7, 17):
            raise ElfError("invalid DT_PLTREL")
        default = 24 if tag(20) == 7 else 16
        tables.append((tag(23), tag(2), default, default))
    for address, size, stride, expected in tables:
        if stride != expected or size % stride:
            raise ElfError("invalid relocation table size")
        start = vaddr(address, size)
        for off in range(start, start + size, stride):
            info = struct.unpack("<Q", checked(data, off + 8, 8))[0]
            relocation_types.add(info & 0xFFFFFFFF)

    return {
        "sha256": hashlib.sha256(data).hexdigest(), "bytes": len(data),
        "architecture": "x86_64", "type": "ET_DYN" if kind == 3 else "ET_EXEC",
        "entry": hex(entry), "interpreter": interpreter,
        "needed": [string(x) for x in tags.get(1, [])],
        "rpath": string(tag(15)) if 15 in tags else None,
        "runpath": string(tag(29)) if 29 in tags else None,
        "required_symbol_versions": required_versions,
        "tls_bytes": sum(p[6] for p in segments if p[0] == 7),
        "relocation_types": sorted(relocation_types), "uses_relr": 36 in tags,
    }


def closure(root_report, sysroot, dirs):
    """Conservative explicit-path inventory; not the glibc loader search algorithm."""
    root = sysroot.resolve()
    reports, missing, pending, seen = {}, [], [root_report], set()
    while pending:
        report = pending.pop(0)
        names = report["needed"] + ([report["interpreter"]] if report["interpreter"] else [])
        for name in names:
            if name in seen:
                continue
            seen.add(name)
            if len(seen) > 256:
                raise ElfError("dependency graph exceeds 256 entries")
            paths = [name] if name.startswith("/") else [d.rstrip("/") + "/" + name for d in dirs]
            found = None
            for virtual in paths:
                parts = PurePosixPath(virtual).parts
                if ".." in parts or "\\" in virtual or ":" in virtual:
                    raise ElfError("unsafe dependency path")
                candidate = root.joinpath(*parts[1:]).resolve()
                if not candidate.is_relative_to(root):
                    raise ElfError("dependency resolves outside sysroot")
                if candidate.is_file():
                    found = candidate
                    break
            if found is None:
                missing.append(name)
                continue
            child = inspect(input_bytes(found))
            child["path"] = found.relative_to(root).as_posix()
            reports[name] = child
            pending.append(child)
    return {"files": reports, "missing": sorted(missing),
            "search_dirs": list(dirs),
            "note": "Explicit paths only; RPATH/RUNPATH, ld.so.cache, dlopen and symbol-version matching are not resolved."}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("--member", help="regular file inside Debian package, e.g. usr/bin/ssh")
    parser.add_argument("--sysroot", type=Path)
    parser.add_argument("--library-dir", action="append", default=[])
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    try:
        result = inspect(input_bytes(args.input, args.member))
        result["input"] = str(args.input)
        result["member"] = args.member
        result["runtime_verified"] = False
        if args.sysroot:
            dirs = tuple(args.library_dir) + DEFAULT_DIRS
            if any(not d.startswith("/") for d in dirs):
                raise ElfError("library directories must be absolute guest paths")
            result["dependencies"] = closure(result, args.sysroot, dirs)
        rendered = json.dumps(result, indent=2, ensure_ascii=False) + "\n"
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(rendered, encoding="utf-8")
        else:
            print(rendered, end="")
        return int(bool(result.get("dependencies", {}).get("missing")))
    except (OSError, ValueError, struct.error, tarfile.TarError) as exc:
        print("ELF inspection failed: " + str(exc), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())

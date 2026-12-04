"""Execute the El Torito loader through real RM/PM/long-mode transitions.

Only generated temporary media are attached to QEMU. The test kernel verifies
every payload byte across multiple 64 KiB copies and a partial final sector.
"""
import contextlib
import io
import pathlib
import subprocess
import sys
import tempfile
import time
import types
import unittest
from unittest import mock

TOOLS = pathlib.Path(__file__).resolve().parents[1]
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
import build_iso
from host_platform import detect, new


KERNEL_ASM = """
bits 64
org 0x100000
times 0x20 db 0
entry:
    mov ax, cs
    cmp ax, 0x08
    jne failed
    mov ax, ss
    cmp ax, 0x10
    jne failed
    mov rsi, payload
    mov rcx, payload_end - payload
.check:
    lodsb
    cmp al, 0xA5
    jne failed
    loop .check
    mov rsi, success
.print:
    lodsb
    test al, al
    jz passed
    out 0xE9, al
    jmp .print
passed:
    mov eax, 0x10
    jmp exit
failed:
    mov eax, 0x11
exit:
    mov dx, 0xF4
    out dx, eax
    cli
.halt:
    hlt
    jmp .halt
success: db 'ISO_BOOT_TEST_OK', 0
payload:
    times (70 * 2048 + 37) - ($ - $$) db 0xA5
payload_end:
"""


class IsoLayoutRegressionTests(unittest.TestCase):
    def test_loader_overlapping_page_tables_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="fsos-iso-layout-") as tmp:
            binary = pathlib.Path(tmp) / "iso_boot.bin"

            def assemble(*args, **kwargs):
                binary.write_bytes(b"\0" * (build_iso.ISO_BOOT_MAX_BYTES + 1))
                return subprocess.CompletedProcess(args, 0, b"", b"")

            inject = types.SimpleNamespace(
                facts=types.SimpleNamespace(tools={"nasm": "nasm"}),
                shell_cmd=assemble)
            with self.assertRaisesRegex(RuntimeError, "overlaps page tables"):
                build_iso._assemble_iso_boot(inject, str(ROOT), tmp,
                                             0x100020, 25, 1)

    def test_size_change_cannot_silently_move_kernel_lba(self):
        with tempfile.TemporaryDirectory(prefix="fsos-iso-layout-") as tmp:
            for name in ("image.img", "kernel.bin", "boot.bin", "kernel.exe"):
                (pathlib.Path(tmp) / name).write_bytes(b"\0" * 512)
            with mock.patch.object(build_iso, "_resolve_entry", return_value=0x100020), \
                 mock.patch.object(build_iso, "_assemble_iso_boot", side_effect=[
                     b"\0" * 2048, b"\0" * 4096]), \
                 contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(RuntimeError, "size changed"):
                    build_iso.build_noemul(str(ROOT), tmp, tmp, None,
                                           str(pathlib.Path(tmp) / "test.iso"))


class IsoBootExecutionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        facts = detect()
        if not facts.tools.get("nasm") or not facts.tools.get("qemu"):
            raise unittest.SkipTest("NASM and qemu-system-x86_64 required")
        cls.inject = new(facts)
        cls.nasm = facts.tools["nasm"]
        cls.qemu = facts.tools["qemu"]

    def build_image(self, tmp, bad_lba=False):
        directory = pathlib.Path(tmp)
        asm = directory / "kernel.asm"
        asm.write_text(KERNEL_ASM, encoding="utf-8")
        subprocess.run([self.nasm, "-f", "bin", "-o",
                        str(directory / "kernel.bin"), str(asm)],
                       check=True, capture_output=True, timeout=15)
        for name in ("image.img", "boot.bin", "kernel.exe"):
            (directory / name).write_bytes(b"\0" * 512)
        original_assemble = build_iso._assemble_iso_boot

        def assemble(inject, repo, build_dir, entry, lba, sectors):
            return original_assemble(inject, repo, build_dir, entry,
                                     0x7FFFFFFF if bad_lba else lba, sectors)

        iso = directory / "test.iso"
        with mock.patch.object(build_iso, "_resolve_entry", return_value=0x100020), \
             mock.patch.object(build_iso, "_assemble_iso_boot", side_effect=assemble), \
             contextlib.redirect_stdout(io.StringIO()):
            build_iso.build_noemul(str(ROOT), tmp, tmp, self.inject, str(iso))
        return iso

    def qemu_command(self, iso, log):
        return [self.qemu, "-accel", "tcg", "-m", "64", "-snapshot",
                "-cdrom", str(iso), "-boot", "d", "-display", "none",
                "-serial", "none", "-monitor", "none", "-no-reboot",
                "-debugcon", "file:" + str(log),
                "-device", "isa-debug-exit,iobase=0xf4,iosize=0x04"]

    def test_multichunk_copy_and_long_mode_entry(self):
        with tempfile.TemporaryDirectory(prefix="fsos-iso-boot-") as tmp:
            iso = self.build_image(tmp)
            log = pathlib.Path(tmp) / "debug.log"
            result = subprocess.run(self.qemu_command(iso, log),
                                    capture_output=True, timeout=20)
            trace = log.read_bytes() if log.exists() else b""
            self.assertEqual(result.returncode, 33,
                             "trace=%r stderr=%r" % (trace, result.stderr))
            self.assertIn(b"ISO_BOOT_TEST_OK", trace)
            self.assertEqual(trace.count(b"e"), 3, trace)

    def test_bios_read_error_is_preserved_by_debug_marker(self):
        with tempfile.TemporaryDirectory(prefix="fsos-iso-error-") as tmp:
            iso = self.build_image(tmp, bad_lba=True)
            log = pathlib.Path(tmp) / "debug.log"
            process = subprocess.Popen(self.qemu_command(iso, log),
                                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            trace = b""
            try:
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if log.exists():
                        trace = log.read_bytes()
                    if b"MF" in trace or process.poll() is not None:
                        break
                    time.sleep(0.05)
            finally:
                if process.poll() is None:
                    process.terminate()
                try:
                    _, stderr = process.communicate(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    _, stderr = process.communicate(timeout=3)
            self.assertIn(b"MF", trace, "trace=%r stderr=%r" % (trace, stderr))
            self.assertNotIn(b"ISO_BOOT_TEST_OK", trace)
            self.assertNotIn(b"c", trace)


if __name__ == "__main__":
    unittest.main()

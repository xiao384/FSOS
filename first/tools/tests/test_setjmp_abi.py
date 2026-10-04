"""Exercise actual exception context assembly and both 64-bit object formats."""
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile
import unittest

PORT = Path(__file__).resolve().parents[2] / "micropython/ports/fsos"


@unittest.skipUnless(shutil.which("nasm"), "NASM required")
class SetjmpTests(unittest.TestCase):
    def test_elf64_and_coff64_assembly(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "context.o"
            for fmt, defines in (("elf64", []), ("win64", ["-d", "MINGW64"])):
                subprocess.run(["nasm", "-f", fmt, *defines, str(PORT / "setjmp.asm"), "-o", str(output)], check=True, capture_output=True)
                data = output.read_bytes()
                self.assertTrue(data.startswith(b"\x7fELF\x02") if fmt == "elf64" else data.startswith(b"\x64\x86"))

    @unittest.skipUnless(shutil.which("gcc") and platform.system() in ("Windows", "Linux") and platform.machine().lower() not in ("arm64", "aarch64"), "x86_64 GCC runtime required")
    def test_native_longjmp_returns_and_does_not_overwrite_buffer(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            source = path / "context.c"
            source.write_text('''#include "setjmp.h"
#include <assert.h>
static struct { unsigned long long before; jmp_buf buffer; unsigned long long after; } context;
int main(void){
    context.before=0x1234;context.after=0x5678;
    volatile int count=0;
    int result=setjmp(context.buffer);
    if(!result){count++;longjmp(context.buffer,42);}
    assert(result==42&&count==1);
    assert(context.before==0x1234&&context.after==0x5678);
    return 0;
}''')
            windows = platform.system() == "Windows"
            obj = path / "context.o"
            subprocess.run(["nasm", "-f", "win64" if windows else "elf64", *(["-d", "MINGW64"] if windows else []), str(PORT / "setjmp.asm"), "-o", str(obj)], check=True, capture_output=True)
            exe = path / "context.exe"
            subprocess.run(["gcc", "-O2", "-I", str(PORT), str(source), str(obj), "-o", str(exe)], check=True, capture_output=True)
            subprocess.run([str(exe)], check=True, capture_output=True, timeout=5)

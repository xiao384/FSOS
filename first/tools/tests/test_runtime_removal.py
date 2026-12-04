"""Delivery builds cannot silently re-enable the retired embedded environments."""
import contextlib
import io
import pathlib
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import fsos
import kernel_build
import pack_uefi
from artifact_check import ArtifactError, ArtifactReport
from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]


class TestRuntimeRemoval(unittest.TestCase):
    def test_old_python_flag_rejects_before_any_build_action(self):
        with mock.patch.object(fsos.subprocess, "call") as child, \
             mock.patch.object(fsos, "BuildContext") as context, \
             contextlib.redirect_stderr(io.StringIO()) as output:
            self.assertEqual(fsos.main(["build", "--with-python"]), fsos.EXIT_ARGS)
        child.assert_not_called()
        context.assert_not_called()
        self.assertIn("removed", output.getvalue())
        with self.assertRaisesRegex(ValueError, "removed"):
            kernel_build.BuildContext(with_python=True)

    def test_delivery_orchestrator_excludes_retired_sources_and_libraries(self):
        with tempfile.TemporaryDirectory() as directory:
            context = types.SimpleNamespace(
                facts=types.SimpleNamespace(tools={name: name for name in ("cc", "cxx", "nasm", "nm", "objcopy")}),
                repo=str(ROOT), build_dir=directory, output_dir=directory,
                clean=False, ensure_dirs=lambda: None, loader_sectors=8,
                layout=types.SimpleNamespace(LBA_USER_SB=7000, DISK_SECTORS=8388608))
            compiled = []
            linked = []

            def compile_one(ctx, log, cache, source, obj):
                compiled.append(pathlib.Path(source).relative_to(ROOT).as_posix())
                return obj

            def link(ctx, log, objects):
                linked.extend(objects)
                return "kernel.exe"

            report = mock.Mock()
            report.verify_build_outputs.return_value = True
            report.summary.return_value = ("PASS", True)
            with mock.patch.object(kernel_build, "step_asm", return_value="boot.obj"), \
                 mock.patch.object(kernel_build, "step_c", side_effect=compile_one), \
                 mock.patch.object(kernel_build, "step_cpp", side_effect=compile_one), \
                 mock.patch.object(kernel_build, "step_link_kernel", side_effect=link), \
                 mock.patch.object(kernel_build, "step_resolve_start", return_value=0x100000), \
                 mock.patch.object(kernel_build, "step_extract_kernel", return_value=("kernel.bin", 512)), \
                 mock.patch.object(kernel_build, "step_boot_sectors", return_value=("boot.bin", "loader.bin")), \
                 mock.patch.object(kernel_build, "step_assemble_image", return_value=("image.img", 2, 11)) as assemble, \
                 mock.patch("artifact_check.ArtifactReport", return_value=report):
                kernel_build.build_kernel(context)
            retired = {"user/devstudio.c", "user/editor.c", "user/lang.c", "user/module.c"}
            self.assertTrue(retired.isdisjoint(compiled))
            self.assertIn("user/runtime_removed.c", compiled)
            self.assertIn("user/vscode.c", compiled)
            self.assertFalse(any(path.endswith(".a") for path in linked))
            self.assertEqual(len(assemble.call_args.args), 6)
            cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
            self.assertIn("tools/retired_kernel_sources.txt", cmake)
            self.assertNotIn("fsos_micropython", cmake)

    def test_uefi_packaging_ignores_stale_module_outputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            for name in ("kernel_clean.bin", "CINT.MOD", "JVM.MOD"):
                (root / name).write_bytes(b"preserved-old-file")
            (root / "uefi_disk.img").write_bytes(b"disk")
            with mock.patch.object(pack_uefi.subprocess, "run", return_value=types.SimpleNamespace(returncode=0)) as child:
                pack_uefi._make_uefi_disk(directory, directory, "BOOTX64.EFI")
            command = child.call_args.args[0]
            self.assertNotIn("--cint", command)
            self.assertNotIn("--jvm", command)
            self.assertEqual((root / "CINT.MOD").read_bytes(), b"preserved-old-file")

    def test_removed_uefi_flags_fail_before_opening_files(self):
        result = subprocess.run([sys.executable, str(ROOT / "tools/make_uefi_disk.py"),
                                 "--kernel", "missing", "--efi", "missing", "--out", "missing",
                                 "--cint", "old.mod"], capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("removed", result.stderr)
        self.assertNotIn("FileNotFoundError", result.stderr)

    def test_artifact_check_rejects_interpreter_payload(self):
        with tempfile.TemporaryDirectory() as directory:
            image = pathlib.Path(directory) / "image.img"
            image.write_bytes(bytes(4096))
            with mock.patch("layout_parse.load_layout", return_value={"LBA_MOD_CINT": 2, "LBA_MOD_JVM": 4}):
                self.assertTrue(ArtifactReport.verify_no_embedded_runtimes(image))
                with image.open("r+b") as stream:
                    stream.seek(2 * 512)
                    stream.write(b"old-runtime")
                with self.assertRaisesRegex(ArtifactError, "retired interpreter"):
                    ArtifactReport.verify_no_embedded_runtimes(image)

    @unittest.skipUnless(shutil.which("gcc"), "native GCC required")
    def test_compatibility_api_never_registers_or_executes_a_runtime(self):
        run_c(r'''
#include <assert.h>
#include <string.h>
#include "runtime_removed.c"
int main(void) {
    lang_init();
    assert(lang_count() == 0 && !lang_get(0) && !lang_find("Python"));
    assert(lang_launch("C/C++", "payload", "x") < 0 && !lang_is_active("C/C++"));
    assert(!mp_available() && strstr(mp_unavailable_reason(), "removed"));
    assert(!mp_fsos_run(0) && mp_fsos_run_str("payload") < 0 && !mp_fsos_run_buffered());
    assert(mod_load_run("Java", "payload", "x") < 0);
    char output[8] = "old";
    console_emit('x'); assert(!console_drain(output, sizeof(output)) && !output[0]);
    return 0;
}
''', [])


if __name__ == "__main__":
    unittest.main()

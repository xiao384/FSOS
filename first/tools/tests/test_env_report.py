#!/usr/bin/env python3
"""test_env_report.py - 环境依赖、构建阻塞条件及补齐命令回归测试。

断言 winget/brew/apt/dnf/pacman 各形态的安装命令正确生成。
"""
import os
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import warnings

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import env_report
from env_report import install_hint, _cmp_version, _parse_version


class TestPackagingDependencies(unittest.TestCase):
    """用最小包导入链检查兼容路径，宿主无需预装打包依赖。"""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "make_uefi_disk.py").write_text(
            "import sys, types, warnings\n"
            "warnings.filterwarnings('ignore')\n"
            "shim = types.ModuleType('pkg_resources')\n"
            "shim.declare_namespace = lambda name: None\n"
            "sys.modules['pkg_resources'] = shim\n", encoding="utf-8")
        (self.root / "pyfatfs").mkdir()
        (self.root / "pyfatfs" / "__init__.py").write_text("", encoding="utf-8")
        (self.root / "pyfatfs" / "PyFat.py").write_text(
            "class PyFat: pass\n", encoding="utf-8")
        (self.root / "pyfatfs" / "PyFatFS.py").write_text(
            "import fs\nclass PyFatFS: pass\n", encoding="utf-8")
        (self.root / "fs.py").write_text(
            "import pkg_resources\npkg_resources.declare_namespace(__name__)\n",
            encoding="utf-8")
        fake_location = patch.object(env_report, "__file__", str(self.root / "env_report.py"))
        fake_location.start()
        self.addCleanup(fake_location.stop)

    def test_compatibility_imports_are_isolated_from_report_process(self):
        filters = list(warnings.filters)
        modules = {name: sys.modules.get(name) for name in
                   ("pkg_resources", "make_uefi_disk", "fs", "pyfatfs.PyFatFS")}
        for module in ("pyfatfs", "fs"):
            with self.subTest(module=module):
                self.assertTrue(env_report.check_python_package(module))
        self.assertEqual(warnings.filters, filters)
        for name, original in modules.items():
            self.assertIs(sys.modules.get(name), original)

    def test_top_level_package_alone_is_not_usable(self):
        (self.root / "pyfatfs" / "PyFatFS.py").unlink()
        for module in ("pyfatfs", "fs"):
            with self.subTest(module=module):
                self.assertFalse(env_report.check_python_package(module))

    def test_broken_transitive_dependency_is_not_usable(self):
        (self.root / "fs.py").write_text(
            "raise ImportError('broken fs dependency')\n", encoding="utf-8")
        for module in ("pyfatfs", "fs"):
            with self.subTest(module=module):
                self.assertFalse(env_report.check_python_package(module))

    def test_subprocess_failure_is_not_usable(self):
        for error in (OSError("cannot start Python"),
                      subprocess.TimeoutExpired("python", 10)):
            with self.subTest(error=type(error).__name__), \
                    patch.object(env_report.subprocess, "run", side_effect=error):
                self.assertFalse(env_report.check_python_package("fs"))

    def test_other_packages_use_normal_import(self):
        with patch.object(env_report.importlib, "import_module") as import_module, \
                patch.object(env_report.subprocess, "run") as run:
            self.assertTrue(env_report.check_python_package("PIL"))
            import_module.assert_called_once_with("PIL")
            run.assert_not_called()


class TestRequiredTools(unittest.TestCase):
    def report(self, missing, skip_userland=""):
        def check_tool(name, names, min_ver, facts):
            return {"name": name, "path": None if name in missing else name,
                    "ok": name not in missing, "version": None, "needs_upgrade": False}

        facts = SimpleNamespace(family="windows", arch_bits=64)
        with patch.object(env_report, "detect", return_value=facts), \
                patch.object(env_report, "new"), \
                patch.object(env_report, "check_tool", side_effect=check_tool), \
                patch.object(env_report, "check_python_package", return_value=True), \
                patch.object(env_report, "check_compiler_usability", return_value=True), \
                patch.dict(os.environ, {"FSOS_SKIP_USERLAND": skip_userland}):
            report, ok = env_report.generate_report(json_output=True)
        return json.loads(report), ok

    def test_retired_micropython_tools_do_not_block(self):
        report, ok = self.report({"ar", "make"})
        self.assertTrue(ok)
        self.assertEqual(report["blocking_missing"], [])
        self.assertEqual(set(report["optional_missing"]), {"ar", "make"})

    def test_default_userland_build_requires_objdump(self):
        report, ok = self.report({"objdump"})
        self.assertFalse(ok)
        self.assertEqual(report["blocking_missing"], ["objdump"])

    def test_skipped_userland_does_not_require_objdump(self):
        for value in ("1", "0"):
            with self.subTest(skip_value=value):
                report, ok = self.report({"objdump"}, skip_userland=value)
                self.assertTrue(ok)
                self.assertEqual(report["blocking_missing"], [])
                self.assertEqual(report["optional_missing"], ["objdump"])

    def test_core_tool_still_blocks(self):
        report, ok = self.report({"nm"}, skip_userland="1")
        self.assertFalse(ok)
        self.assertEqual(report["blocking_missing"], ["nm"])


class TestInstallHints(unittest.TestCase):

    def test_windows_nasm(self):
        self.assertIn("winget", install_hint("windows", "nasm"))

    def test_macos_qemu(self):
        self.assertIn("brew", install_hint("macos", "qemu"))

    def test_linux_nasm(self):
        self.assertIn("apt", install_hint("linux", "nasm"))

    def test_linux_cc(self):
        hint = install_hint("linux", "cc")
        self.assertTrue("apt" in hint or "dnf" in hint or "pacman" in hint)

    def test_unknown_family_fallback(self):
        hint = install_hint("freebsd", "nasm")
        self.assertIsInstance(hint, str)


class TestVersionParsing(unittest.TestCase):

    def test_parse_simple(self):
        self.assertEqual(_parse_version("NASM version 2.16.03"), "2.16.03")

    def test_parse_gcc(self):
        self.assertEqual(_parse_version("gcc (GCC) 15.2.0"), "15.2.0")

    def test_parse_none(self):
        self.assertIsNone(_parse_version("no version here"))

    def test_cmp_equal(self):
        self.assertEqual(_cmp_version("2.14", "2.14"), 0)

    def test_cmp_less(self):
        self.assertEqual(_cmp_version("2.13", "2.14"), -1)

    def test_cmp_greater(self):
        self.assertEqual(_cmp_version("2.15", "2.14"), 1)

    def test_cmp_multi_dot(self):
        self.assertEqual(_cmp_version("2.16.03", "2.16"), 1)


if __name__ == "__main__":
    unittest.main()

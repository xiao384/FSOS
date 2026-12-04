"""Verifier evidence and resource cleanup, using a stubbed VM instead of QEMU."""
import io
import json
import pathlib
import sys
import tempfile
import types
import unittest
from contextlib import ExitStack, redirect_stdout
from unittest.mock import Mock, patch

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import verify_linux_terminal as tool


class LinuxTerminalVerifierTests(unittest.TestCase):
    def setUp(self):
        self.stack = ExitStack()
        self.addCleanup(self.stack.close)
        self.directory = pathlib.Path(self.stack.enter_context(tempfile.TemporaryDirectory()))
        self.output = self.directory / 'evidence'
        self.source = self.directory / 'uefi.img'
        self.source.write_bytes(b'full original image')
        self.variables = self.directory / 'vars.fd'
        self.variables.write_bytes(b'original variables')
        self.window = types.SimpleNamespace(open=1, minimized=0, x=40, y=50, w=320, h=240)
        self.probe = types.SimpleNamespace(app=Mock(return_value=self.window))
        self.vm = Mock()
        self.vm.key.side_effect = self.key
        self.launch_args = None
        self.copied_vars = None
        self.wait_failure = None
        self.cleanup_error = None
        self.vm.close.side_effect = self.close
        self.fixture = self.stack.enter_context(patch.object(tool, 'fixture', return_value=self.directory / 'fixture.img'))
        self.launch = self.stack.enter_context(patch.object(tool, 'DesktopVM', side_effect=self.create_vm))
        self.stack.enter_context(patch.object(tool, 'GuestProbe', return_value=self.probe))
        self.stack.enter_context(patch.object(tool, 'font_table', return_value={}))
        self.stack.enter_context(patch.object(tool, 'resolve_ovmf', return_value=('CODE.fd', self.variables)))
        self.stack.enter_context(patch.object(tool, 'terminal_lines', return_value=[
            'shellready', '/', '/home', 'HELLO.ELF',
            'ssh -V: loader does not support this ELF yet (P2 remaining).']))
        self.stack.enter_context(patch.object(tool, 'wait_for', side_effect=self.wait))
        self.stack.enter_context(patch.object(tool.time, 'sleep', return_value=None))
        self.stdout = io.StringIO()
        self.stack.enter_context(redirect_stdout(self.stdout))

    def create_vm(self, image, output, extra_args):
        self.launch_args = (image, output, extra_args)
        (output / 'serial.log').write_bytes(b'FSOS_BOOT_OK\n')
        for argument in extra_args:
            if argument.startswith('if=pflash,format=raw,file='):
                self.copied_vars = pathlib.Path(argument.split('file=', 1)[1])
                self.assertEqual(self.copied_vars.read_bytes(), b'original variables')
                self.copied_vars.write_bytes(b'firmware update')
        return self.vm

    def key(self, value):
        if value == 'alt-f4':
            self.window.open = 0

    def close(self):
        if self.copied_vars is not None:
            self.assertTrue(self.copied_vars.exists(), 'vars must remain until QEMU stops')
        if self.cleanup_error:
            raise RuntimeError(self.cleanup_error)

    def wait(self, predicate, message, timeout=25):
        if message == self.wait_failure:
            raise AssertionError(message)
        self.assertTrue(predicate(), message)

    def run_verify(self, **kwargs):
        tool.verify(str(self.source), str(self.output), **kwargs)

    def report(self):
        return json.loads((self.output / 'results.json').read_text(encoding='utf-8'))

    def test_success_keeps_all_command_evidence(self):
        self.run_verify()
        report = self.report()
        self.assertEqual(report['status'], 'PASS')
        self.assertEqual(report['close'], 'pass')
        self.assertEqual(len(report['commands']), 5)
        self.assertTrue(all(record['status'] == 'PASS' for record in report['commands']))
        self.vm.close.assert_called_once_with()
        self.assertFalse((self.output / 'results.json.tmp').exists())

    def test_close_timeout_preserves_prior_results_and_failure_step(self):
        self.wait_failure = 'terminal close'
        with self.assertRaisesRegex(AssertionError, 'terminal close'):
            self.run_verify()
        report = self.report()
        self.assertEqual(report['status'], 'FAIL')
        self.assertEqual(report['failed_step'], 'terminal close')
        self.assertEqual(report['close'], 'fail')
        self.assertEqual(len(report['commands']), 5)
        self.assertTrue(all(record['status'] == 'PASS' for record in report['commands']))
        self.assertTrue(any('loader does not support this ELF' in s for s in report['ssh']))
        self.assertEqual(report['terminal_state']['open'], 0)
        self.vm.capture.assert_any_call('failure')
        self.vm.close.assert_called_once_with()
        self.assertNotIn('PASS:', self.stdout.getvalue())

    def test_command_timeout_keeps_partial_output(self):
        self.wait_failure = 'No expected Linux output: pwd'
        with self.assertRaisesRegex(AssertionError, 'pwd'):
            self.run_verify()
        report = self.report()
        self.assertEqual(report['failed_step'], 'command: pwd')
        self.assertEqual([entry['status'] for entry in report['commands']], ['PASS', 'FAIL'])
        self.assertTrue(report['commands'][-1]['output'])

    def test_boot_failure_replaces_old_success_report(self):
        self.output.mkdir()
        (self.output / 'results.json').write_text('{"status": "PASS"}', encoding='utf-8')
        self.wait_failure = 'boot'
        with self.assertRaisesRegex(AssertionError, 'boot'):
            self.run_verify()
        self.assertEqual(self.report()['failed_step'], 'boot')
        self.assertEqual(self.report()['commands'], [])

    def test_fixture_failure_still_writes_report(self):
        self.fixture.side_effect = OSError('bad image')
        with self.assertRaisesRegex(OSError, 'bad image'):
            self.run_verify()
        self.assertEqual(self.report()['failed_step'], 'fixture')
        self.launch.assert_not_called()

    def test_probe_initialization_failure_closes_vm(self):
        with patch.object(tool, 'GuestProbe', side_effect=RuntimeError('missing symbols')):
            with self.assertRaisesRegex(RuntimeError, 'missing symbols'):
                self.run_verify()
        self.assertEqual(self.report()['failed_step'], 'probe initialization')
        self.vm.close.assert_called_once_with()

    def test_diagnostic_and_cleanup_errors_do_not_hide_original_failure(self):
        self.wait_failure = 'terminal close'
        self.vm.capture.side_effect = lambda name: (_ for _ in ()).throw(RuntimeError('no screenshot')) if name == 'failure' else None
        self.cleanup_error = 'close failed'
        with self.assertRaisesRegex(AssertionError, 'terminal close'):
            self.run_verify()
        report = self.report()
        self.assertEqual(report['failed_step'], 'terminal close')
        self.assertEqual(report['capture_error'], 'no screenshot')
        self.assertEqual(report['cleanup_error']['message'], 'close failed')

    def test_cleanup_failure_cannot_be_reported_as_pass(self):
        self.cleanup_error = 'close failed'
        with self.assertRaisesRegex(RuntimeError, 'close failed'):
            self.run_verify()
        self.assertEqual(self.report()['status'], 'FAIL')
        self.assertEqual(self.report()['failed_step'], 'cleanup')
        self.assertNotIn('PASS:', self.stdout.getvalue())

    def test_kernel_panic_after_commands_fails_and_keeps_evidence(self):
        def capture(name):
            if name == 'linux-terminal':
                with (self.output / 'serial.log').open('ab') as serial:
                    serial.write(b'\n[dump] reason=nmi vector=0x0000000000000000\n')
        self.vm.capture.side_effect = capture
        with self.assertRaisesRegex(RuntimeError, 'fatal kernel diagnostic'):
            self.run_verify()
        self.assertEqual(self.report()['failed_step'], 'kernel exception check')
        self.assertTrue(all(record['status'] == 'PASS' for record in self.report()['commands']))
        self.vm.close.assert_called_once_with()
        self.assertNotIn('PASS:', self.stdout.getvalue())

    def test_uefi_uses_full_image_and_cleans_firmware_copy(self):
        self.run_verify(firmware='uefi')
        self.fixture.assert_not_called()
        self.assertEqual(self.launch_args[0], self.source.resolve())
        self.assertIn('if=pflash,format=raw,readonly=on,file=CODE.fd', self.launch_args[2])
        self.assertEqual(self.launch_args[2][-2:], ['-m', '1024'])
        self.assertFalse(self.copied_vars.parent.exists())
        self.assertEqual(self.variables.read_bytes(), b'original variables')
        self.assertEqual(self.source.read_bytes(), b'full original image')
        self.assertEqual(self.report()['firmware'], 'uefi')

    def test_uefi_failure_cleans_firmware_copy(self):
        self.wait_failure = 'boot'
        with self.assertRaisesRegex(AssertionError, 'boot'):
            self.run_verify(firmware='uefi')
        self.assertFalse(self.copied_vars.parent.exists())
        self.assertEqual(self.variables.read_bytes(), b'original variables')

    def test_uefi_missing_firmware_never_launches(self):
        with patch.object(tool, 'resolve_ovmf', return_value=(None, None)):
            with self.assertRaisesRegex(RuntimeError, 'OVMF not found'):
                self.run_verify(firmware='uefi')
        self.launch.assert_not_called()
        self.fixture.assert_not_called()
        self.assertEqual(self.report()['status'], 'FAIL')

    def test_unsupported_firmware_never_launches(self):
        with self.assertRaisesRegex(ValueError, 'firmware must be'):
            self.run_verify(firmware='unknown')
        self.launch.assert_not_called()

    def test_iso_boot_uses_disposable_data_disk_and_prevents_disk_fallback(self):
        iso = self.directory / 'boot.iso'
        iso.write_bytes(b'original ISO')
        self.run_verify(cdrom=str(iso))
        self.fixture.assert_called_once_with(str(self.source), self.output.resolve() / 'test-only.img', 640, 480)
        self.assertEqual(self.launch_args[0], self.directory / 'fixture.img')
        args = self.launch_args[2]
        self.assertEqual(args[args.index('-cdrom') + 1], str(iso.resolve()))
        self.assertEqual(args[args.index('-boot') + 1], 'order=d,strict=on')
        self.assertEqual(self.report()['cdrom'], str(iso.resolve()))
        self.assertEqual(self.report()['data_disk'], str(self.source.resolve()))
        self.assertEqual(iso.read_bytes(), b'original ISO')
        self.assertEqual(self.source.read_bytes(), b'full original image')

    def test_iso_rejects_missing_conflicting_or_uefi_media_before_fixture(self):
        iso = self.directory / 'boot.iso'
        iso.write_bytes(b'original ISO')
        cases = [({'cdrom': str(iso), 'firmware': 'uefi'}, ValueError),
                 ({'cdrom': str(self.directory / 'missing.iso')}, FileNotFoundError),
                 ({'cdrom': str(self.source)}, ValueError)]
        for kwargs, exception in cases:
            with self.subTest(kwargs=kwargs), self.assertRaises(exception):
                self.run_verify(**kwargs)
            self.assertEqual(self.report()['status'], 'FAIL')
        self.fixture.assert_not_called()
        self.launch.assert_not_called()

    def test_iso_cannot_be_overwritten_by_fixed_fixture_target(self):
        self.output.mkdir()
        iso = self.output / 'test-only.img'
        iso.write_bytes(b'preserve boot ISO bytes')
        with self.assertRaisesRegex(ValueError, 'overwrite the boot ISO'):
            self.run_verify(cdrom=str(iso))
        self.fixture.assert_not_called()
        self.launch.assert_not_called()
        self.assertEqual(iso.read_bytes(), b'preserve boot ISO bytes')
        self.assertEqual(self.report()['status'], 'FAIL')


if __name__ == '__main__':
    unittest.main()

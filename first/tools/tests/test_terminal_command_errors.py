"""Distinguish ash's nonfatal job-control warning from actual command errors."""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from verify_linux_terminal import command_errors


class TerminalCommandErrorTests(unittest.TestCase):
    def test_standard_warning_and_wrapped_prefix_are_nonfatal(self):
        for output in (["ash: can't access tty; job control turned off"],
                       ["ash: can't access tty; job control tu", 'rned off', 'kept'],
                       ["ash: can't access tty;", ' job control turned off']):
            with self.subTest(output=output):
                self.assertEqual(command_errors(output), [])

    def test_warning_does_not_hide_real_command_errors(self):
        for error in ("ash: missing: not found", 'Cannot launch /bin/missing',
                      'cat: cannot open /missing', "ash: can't open /missing"):
            with self.subTest(error=error):
                self.assertEqual(command_errors([
                    "ash: can't access tty; job control tu", 'rned off', error]), [error])

    def test_similar_but_nonstandard_messages_remain_errors(self):
        for line in ("ash: can't access tty; unexpected failure",
                     "ash: can't access tty; job control turned off: cannot open file",
                     "prefix ash: can't access tty; job control turned off",
                     "other: can't access tty; job control turned off",
                     "ash: can't access tty"):
            with self.subTest(line=line):
                self.assertEqual(command_errors([line]), [line])


if __name__ == '__main__':
    unittest.main()

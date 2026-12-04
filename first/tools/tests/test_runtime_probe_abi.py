"""Compare the guest probe's window layout against the production C header."""
import ctypes
import pathlib
import shutil
import sys
import unittest
from unittest.mock import Mock

from test_gui_framework import run_c

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from runtime_probe import App, GuestProbe


class RuntimeProbeAbiTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("gcc"), "native GCC required for real app_t ABI check")
    def test_window_layout_matches_production_header(self):
        checks = ["_Static_assert(sizeof(void*) == 8, \"64-bit host required\");",
                  "_Static_assert(sizeof(app_t) == %d, \"app_t size changed\");" % ctypes.sizeof(App)]
        for name, _ in App._fields_:
            checks.append('_Static_assert(offsetof(app_t, %s) == %d, "%s offset changed");' % (
                name, getattr(App, name).offset, name))
        run_c('#include <stddef.h>\n#include "window.h"\n' + '\n'.join(checks)
              + '\nint main(void) { return 0; }\n', [], stub_gfx=False)

    def test_terminal_slot_uses_full_c_array_stride(self):
        probe = GuestProbe.__new__(GuestProbe)
        window = App()
        window.open = 1
        window.w, window.h = 320, 240
        probe.read = Mock(return_value=bytes(window))
        terminal = probe.app(13)
        probe.read.assert_called_once_with("g_app", ctypes.sizeof(App), 13 * ctypes.sizeof(App))
        self.assertEqual((terminal.open, terminal.w, terminal.h), (1, 320, 240))


if __name__ == "__main__":
    unittest.main()

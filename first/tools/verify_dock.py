"""Verify Dock actions and reboot persistence in disposable QEMU snapshots."""
import argparse
import json
import pathlib
import struct
import time
from PIL import Image, ImageChops
from runtime_probe import GuestProbe, fixture
from verify_gui import DesktopVM
from verify_connectivity import wait_for


def verify(image, output):
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    for width, height in ((640, 480), (1920, 1080)):
        directory = output / f'{width}x{height}'
        directory.mkdir(exist_ok=True)
        disk = fixture(image, directory / 'test-only.img', width, height)
        vm = DesktopVM(disk, directory, allow_reboot=True, extra_args=['-nic', 'user,model=e1000'])
        probe = GuestProbe(vm)
        serial = directory / 'serial.log'

        def click(x, y, button='left'):
            vm.move(x, y)
            time.sleep(.3)
            for down in (True, False):
                vm.command('input-send-event', events=[{'type': 'btn', 'data': {'button': button, 'down': down}}])
                # A quick press must survive a slower high-resolution redraw.
                time.sleep(.05 if down else .7)

        def point(app):
            pins = probe.pins()
            apps = [-8, -9] + [-2 if a == 8 else a for a in pins]
            for i in range(17):
                if probe.app(i).open and i not in apps:
                    apps.append(i)
            tile, spacing, dh, bottom = (48, 14, 64, 8) if height >= 900 else (40, 12, 56, 6)
            total = len(apps) * (tile + spacing) + spacing
            if total > width * 90 // 100:
                tile = (width * 90 // 100 - spacing) // len(apps) - spacing
                total = len(apps) * (tile + spacing) + spacing
            index = apps.index(app)
            return ((width - total) // 2 + spacing // 2 + index * (tile + spacing) + tile // 2,
                    height - bottom - dh // 2)

        def menu(app, row):
            click(*point(app), button='right')
            wait_for(lambda: probe.integer('menu_open') == 1, 'Dock context menu did not open')
            x, y = probe.integer('menu_x'), probe.integer('menu_y')
            rh = (probe.integer('menu_h') - 8) // 8
            vm.capture('dock-menu')
            click(x + 40, y + 4 + (row + 1) * rh + rh // 2)

        def settled_dock(name):
            vm.move(width // 2, height // 2)
            wait_for(lambda: probe.integer('g_dock_state') == 0, 'Dock did not settle')
            vm.capture(name)
            with Image.open(directory / (name + '.png')) as shot:
                return shot.crop((0, max(0, height - 170), width, height)).convert('RGB')

        try:
            wait_for(lambda: serial.exists() and b'FSOS_BOOT_OK' in serial.read_bytes(), 'Boot failed')
            wait_for(lambda: probe.integer('g_tip_visible') == 0, 'Welcome hint did not expire', timeout=60)
            assert vm.capture('desktop') == (width, height)
            baseline = settled_dock('dock-idle')
            vm.move(*point(6))
            wait_for(lambda: struct.unpack('<iii', probe.read('g_tip', 12))[2] == 1,
                     'Stationary pointer did not show the Dock tooltip')
            vm.capture('dock-tooltip')
            returned = settled_dock('dock-hover-cleared')
            assert ImageChops.difference(baseline, returned).getbbox() is None, 'Dock left pixels behind after hover'
            click(*point(6))
            wait_for(lambda: probe.app(6).open and not probe.app(6).minimized, 'Dock launch failed')
            click(*point(6))
            wait_for(lambda: probe.app(6).minimized, 'Dock minimize failed')
            vm.capture('dock-minimized')
            click(*point(6))
            wait_for(lambda: not probe.app(6).minimized, 'Dock restore failed')
            menu(6, 1)
            wait_for(lambda: probe.app(6).minimized, 'Context menu minimize failed')
            menu(6, 0)
            wait_for(lambda: not probe.app(6).minimized, 'Context menu restore failed')
            menu(6, 2)
            wait_for(lambda: not probe.app(6).open, 'Dock close failed')

            menu(5, 4)
            wait_for(lambda: probe.pins() == [5, 6, 8, 4, 3], 'Pin reorder failed')
            click(*point(5))
            wait_for(lambda: probe.app(5).open, 'Editor launch failed')
            menu(5, 3)
            wait_for(lambda: probe.pins() == [6, 8, 4, 3], 'Unpin failed')
            assert probe.app(5).open, 'Unpin unexpectedly closed the running app'
            menu(5, 3)
            wait_for(lambda: probe.pins() == [6, 8, 4, 3, 5], 'Pin running app failed')
            vm.capture('dock-custom-order')

            start = serial.stat().st_size
            vm.command('system_reset')
            wait_for(lambda: b'FSOS_BOOT_OK' in serial.read_bytes()[start:], 'Reboot failed')
            time.sleep(4)
            assert probe.pins() == [6, 8, 4, 3, 5], 'Dock preferences did not survive reboot'
            assert probe.integer('pin_count') == 5
            assert list(probe.read('pinned', 5)) == [6, 8, 4, 3, 5], 'Dock did not load saved order'
            vm.capture('dock-reboot-persisted')
            click(*point(-2))
            wait_for(lambda: any(probe.app(i).open for i in range(13, 17)), 'Dock terminal launch failed')
            vm.capture('dock-terminal-running')
            assert b'EXCEPTION' not in serial.read_bytes(), 'Kernel exception'
            report = {'resolution': [width, height], 'stationary_tooltip_and_pixel_cleanup': 'pass',
                      'launch_minimize_restore_close': 'pass', 'context_minimize_restore': 'pass',
                      'pin_unpin_reorder_reboot': 'pass', 'terminal': 'pass'}
            (directory / 'results.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
            print(f'PASS {width}x{height}: stationary tooltip and clean pixels, launch/minimize/restore/close, context actions, pin/unpin/reorder, reboot persistence, terminal', flush=True)
        except Exception:
            vm.capture('failure')
            print(f'Dock failure: pins={probe.pins()}, menu={probe.integer("menu_open")}, '
                  f'mouse=({probe.integer("s_draw_mx")},{probe.integer("s_draw_my")})', flush=True)
            raise
        finally:
            vm.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/dock-runtime')
    args = parser.parse_args()
    verify(args.image, args.output)

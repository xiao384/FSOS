"""Regression checks for title-minimize focus and idle desktop context menus.

Uses a disposable QEMU snapshot; the supplied image is never modified.
"""
import argparse
import json
import pathlib
import time

from runtime_probe import GuestProbe, fixture
from verify_connectivity import wait_for
from verify_gui import DesktopVM


def verify(image, output):
    out = pathlib.Path(output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    disk = fixture(image, out / 'test-only.img', 640, 480)  # animations off
    vm = DesktopVM(disk, out, extra_args=['-nic', 'none'])
    probe = GuestProbe(vm)
    serial = out / 'serial.log'
    try:
        wait_for(lambda: serial.exists() and b'FSOS_BOOT_OK' in serial.read_bytes(),
                 'Boot failed', timeout=60)
        wait_for(lambda: probe.integer('g_tip_visible') == 0,
                 'Welcome hint did not expire', timeout=60)
        vm.key('meta_l-e')
        wait_for(lambda: probe.app(6).open, 'File manager did not open')
        vm.key('meta_l-i')
        wait_for(lambda: probe.app(3).open, 'Settings did not open')
        app = probe.app(3)
        vm.capture('before-minimize')
        vm.click(app.x + 42, app.y + 16)
        wait_for(lambda: probe.app(3).minimized, 'Title minimize failed')
        assert probe.integer('g_focus') == 6, 'Hidden window retained keyboard focus'
        vm.capture('after-minimize')
        vm.key('meta_l-d')
        vm.move(620, 100)
        time.sleep(4)
        idle_fps = probe.integer('g_fps')
        for down in (True, False):
            vm.command('input-send-event', events=[{
                'type': 'btn', 'data': {'button': 'right', 'down': down}}])
            time.sleep(.1)
        wait_for(lambda: probe.integer('g_ctx_open') == 1, 'Context menu did not open')
        time.sleep(4)
        samples = []
        for _ in range(3):
            samples.append(probe.integer('g_fps'))
            time.sleep(1.2)
        assert max(samples) <= max(3, idle_fps + 2), ('Idle menu keeps repainting', samples)
        vm.capture('idle-context-menu')
        vm.click(620, 300)
        wait_for(lambda: probe.integer('g_ctx_open') == 0, 'Context menu did not dismiss')
        vm.capture('context-dismissed')
        assert b'EXCEPTION' not in serial.read_bytes(), 'Guest exception'
        report = {'title_minimize_focus': 6, 'idle_fps': idle_fps,
                  'stationary_context_fps': samples, 'context_dismiss': 'pass'}
        (out / 'results.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
        print('PASS audit UI', report, flush=True)
    except Exception:
        vm.capture('failure')
        raise
    finally:
        vm.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/audit-fixes-ui')
    args = parser.parse_args()
    verify(args.image, args.output)

"""Exercise real desktop pixels and input in disposable QEMU snapshots."""
import argparse
import json
import pathlib
import re
import struct
import time

from PIL import Image, ImageChops, ImageDraw
from runtime_probe import GuestProbe, fixture
from verify_connectivity import wait_for
from verify_gui import DesktopVM

ROOT = pathlib.Path(__file__).resolve().parents[1]


def font_table():
    source = (ROOT / 'boot/uefi/font8x8.h').read_text(encoding='utf-8')
    source = re.sub(r'//[^\n]*|/\*.*?\*/', '', source, flags=re.S)
    body = source[source.index('{'):source.rindex('}')]
    values = bytes(int(v, 16) for v in re.findall(r'0x([0-9a-fA-F]{2})\b', body))
    assert len(values) == 96 * 8
    return {values[i * 8:(i + 1) * 8]: chr(i + 32) for i in range(96)}


def terminal_surface(probe):
    # Read only the stable prefix of sg_win_t; the event queue is deliberately
    # not part of this probe, so queue capacity changes cannot skew offsets.
    used, pid, width, height, stride, surface, snapshot = struct.unpack(
        '<5i4xQQ', probe.read('g_wins', 40))
    assert used and surface and width > 0 and height > 0
    return width, height, stride, probe.memory(surface, stride * height)


def terminal_lines(probe, font):
    w, h, stride, pixels = terminal_surface(probe)
    background = pixels[0]
    result = []
    for row in range(h // 10):
        chars = []
        for col in range(min(96, (w - 4) // 8)):
            glyph = bytes(sum((pixels[(row * 10 + 1 + y) * stride + 2 + col * 8 + x]
                               != background) << y for y in range(8)) for x in range(8))
            chars.append(font.get(glyph, '?'))
        result.append(''.join(chars).rstrip())
    return result


def burst(vm, text):
    for char in text:
        code = 'spc' if char == ' ' else char
        for down in (True, False):
            vm.command('input-send-event', events=[{
                'type': 'key', 'data': {'down': down, 'key': {'type': 'qcode', 'data': code}}}])
        # PS/2 has its own small hardware FIFO. Exercise fast human input,
        # without injecting a physically impossible instantaneous FIFO burst.
        time.sleep(.015)


def stable_frames(vm, probe, label, seconds=10):
    app = probe.app(13)
    w, h, _, _ = terminal_surface(probe)
    input_y = app.y + app.h - h - 8 + (h // 10 - 1) * 10
    mask = Image.new('RGB', (vm.width, vm.height), (255, 255, 255))
    draw = ImageDraw.Draw(mask)
    draw.rectangle((0, 0, vm.width, 55), fill=0)  # clock/network indicators
    draw.rectangle((app.x + 10, input_y, app.x + 10 + w, input_y + 10), fill=0)
    target = vm.output / 'sample.png'
    base = None
    samples = 0
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        vm.command('screendump', filename=str(target), format='png')
        with Image.open(target) as shot:
            frame = ImageChops.multiply(shot.convert('RGB'), mask)
        if base is None:
            base = frame
            frame.save(vm.output / (label + '-baseline.png'))
        else:
            diff = ImageChops.difference(base, frame)
            if diff.getbbox():
                frame.save(vm.output / (label + '-changed.png'))
                diff.save(vm.output / (label + '-diff.png'))
                raise AssertionError((label, 'unexpected pixel changes', diff.getbbox()))
        samples += 1
        time.sleep(.15)
    assert samples >= 10, samples
    return samples


def verify(image, output, sizes):
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    font = font_table()
    reports = []
    for width, height in sizes:
        directory = output / f'{width}x{height}'
        directory.mkdir(exist_ok=True)
        disk = fixture(image, directory / 'test-only.img', width, height)
        vm = DesktopVM(disk, directory, extra_args=['-nic', 'user,model=e1000'])
        probe = GuestProbe(vm)
        serial = directory / 'serial.log'
        try:
            wait_for(lambda: serial.exists() and b'FSOS_BOOT_OK' in serial.read_bytes(), 'Boot failed')
            # Guest timers can run slower under software emulation. Observe
            # the actual hint state instead of assuming ten host seconds.
            wait_for(lambda: probe.integer('g_tip_visible') == 0, 'Welcome hint did not expire', timeout=60)
            time.sleep(1)
            assert vm.capture('desktop') == (width, height)
            vm.key('ctrl-alt-t')
            wait_for(lambda: probe.app(13).open, 'Terminal did not open')
            wait_for(lambda: b'terminal: self-test complete' in serial.read_bytes(), 'Terminal failed')
            time.sleep(2)
            vm.move(width - 8, height // 2)
            vm.capture('terminal')
            idle = stable_frames(vm, probe, 'idle')

            text = 'abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwx'
            start = time.monotonic()
            burst(vm, 'echo ' + text)
            vm.key('ret')
            wait_for(lambda: text in ''.join(terminal_lines(probe, font)), 'Rapid input lost characters')
            elapsed = round(time.monotonic() - start, 3)
            vm.capture('terminal-fast-input')

            # Exercise the actual title buttons at theme-derived geometry.
            large = height >= 900
            radius, spacing, margin = (7, 10, 14) if large else (6, 8, 12)
            def title_button(index):
                a = probe.app(13)
                _, sh, _, _ = terminal_surface(probe)
                title = a.h - sh - 16
                vm.click(a.x + margin + index * (2 * radius + spacing) + radius,
                         a.y + title // 2)

            original = probe.app(13)
            title_button(2)
            wait_for(lambda: probe.app(13).maximized, 'Maximize failed')
            time.sleep(2)
            assert terminal_surface(probe)[0] == width - 20, 'Client did not resize'
            vm.move(width - 8, height // 2)
            vm.capture('terminal-maximized')
            maximized = stable_frames(vm, probe, 'maximized', 5)
            title_button(2)
            wait_for(lambda: not probe.app(13).maximized, 'Restore failed')
            time.sleep(2)
            a = probe.app(13)
            assert (a.x, a.y, a.w, a.h) == (original.x, original.y, original.w, original.h)
            vm.drag((a.x + a.w - 2, a.y + a.h - 2),
                    (min(width - 12, a.x + a.w + 75), min(height - 100, a.y + a.h + 50)))
            time.sleep(2)
            a = probe.app(13)
            assert terminal_surface(probe)[0] == a.w - 20, 'Drag resize did not reach client'
            vm.capture('terminal-resized')
            vm.key('pgup')
            time.sleep(.3)
            vm.capture('terminal-history')
            vm.key('pgdn')
            title_button(1)
            wait_for(lambda: probe.app(13).minimized, 'Minimize failed')
            time.sleep(.5)
            vm.capture('terminal-minimized')
            # Running clients have their own Dock item after pinned launchers.
            tile, spacing, dock_h, bottom = (48, 14, 64, 8) if large else (40, 12, 56, 6)
            count = 2 + len(probe.pins()) + 1
            total = count * (tile + spacing) + spacing
            if total > width * 90 // 100:
                tile = (width * 90 // 100 - spacing) // count - spacing
                total = count * (tile + spacing) + spacing
            vm.click((width - total) // 2 + spacing // 2 + (count - 1) * (tile + spacing) + tile // 2,
                     height - bottom - dock_h // 2)
            wait_for(lambda: not probe.app(13).minimized, 'Dock terminal restore failed')
            time.sleep(1)
            vm.key('alt-f4')
            wait_for(lambda: not probe.app(13).open, 'Close shortcut failed')
            vm.key('meta_l-i')
            wait_for(lambda: probe.app(3).open, 'Settings shortcut failed')
            vm.capture('settings')
            assert b'EXCEPTION' not in serial.read_bytes(), 'Guest exception'
            reports.append({'resolution': [width, height], 'idle_samples': idle,
                            'maximized_samples': maximized, 'burst_characters': len(text) + 5,
                            'burst_input_and_echo_seconds': elapsed,
                            'window_controls_resize_history_settings': 'pass'})
            (directory / 'results.json').write_text(json.dumps(reports[-1], indent=2), encoding='utf-8')
            print('PASS UI', reports[-1], flush=True)
        except Exception:
            vm.capture('failure')
            raise
        finally:
            vm.close()
    (output / 'results.json').write_text(json.dumps(reports, indent=2), encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/ui-stability')
    parser.add_argument('--size', action='append', help='e.g. 640x480; repeat for more modes')
    args = parser.parse_args()
    sizes = [tuple(map(int, s.split('x'))) for s in (args.size or ['640x480', '1920x1080'])]
    verify(args.image, args.output, sizes)

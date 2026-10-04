"""Check visible window symbols and mouse actions in disposable QEMU sessions."""
import argparse
import pathlib
import struct
import tempfile
import time
from verify_gui import DesktopVM
from verify_display import geometry


def verify(image, output):
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    for width, height in ((640, 480), (1920, 1080)):
        with tempfile.TemporaryDirectory(prefix='controls-', dir=output) as directory:
            fixture = pathlib.Path(directory) / 'controls.img'
            with open(image, 'rb') as src, fixture.open('wb') as dst:
                dst.write(src.read(4 * 1024 * 1024))
                dst.truncate(16 * 1024 * 1024)
            cfg = bytearray(512)
            struct.pack_into('<I', cfg, 0, 0x50434653)
            struct.pack_into('<HHB', cfg, 26, width, height, 32)
            cfg[32:36] = bytes((0xA1, 0, 0, 0))  # dark, animations/effects off
            with fixture.open('r+b') as dst:
                dst.seek(7020 * 512)
                dst.write(cfg)
            vm = DesktopVM(fixture, output / f'{width}x{height}')
            large = height >= 900
            title, radius, spacing, margin = (44, 7, 10, 14) if large else (32, 6, 8, 12)
            x, y, w, h, row, sidebar = geometry(width, height)
            wx, wy = x - 10, y - title - 8
            probe = (x + sidebar + 30, y + h - 2 * row)
            pitch = 2 * radius + spacing
            ink = (7, 21, 37)

            def key(value):
                vm.key(value)
                time.sleep(2)

            def click(px, py):
                vm.move(px, py)
                time.sleep(.6)
                vm.button(True)
                time.sleep(.6)
                vm.button(False)
                time.sleep(1)

            def sample(name):
                vm.move(width - 8, height // 2)
                time.sleep(.6)
                assert vm.capture(name) == (width, height)
                ppm = vm.output / (name + '.ppm')
                vm.command('screendump', filename=str(ppm), format='ppm')
                header, dim, maximum, pixels = ppm.read_bytes().split(b'\n', 3)
                assert header == b'P6' and maximum == b'255'
                assert tuple(map(int, dim.split())) == (width, height)
                return lambda px, py: tuple(pixels[(py * width + px) * 3:(py * width + px) * 3 + 3])

            def symbols(at, left, top, maximized=False):
                cx, cy, q = left + margin + radius, top + title // 2, radius - 3
                # X, horizontal bar, square / overlapping restore squares.
                assert at(cx, cy) == ink and at(cx - q, cy - q) == ink
                assert at(cx, cy - q) != ink
                assert at(cx + pitch, cy) == ink
                assert at(cx + pitch, cy - q) != ink
                mx = cx + 2 * pitch
                assert at(mx - q, cy + q) == ink
                assert (at(mx - q, cy - q) == ink) != maximized

            try:
                time.sleep(8)
                vm.capture('desktop')
                key('meta_l-i')
                dark = sample('dark-controls')
                symbols(dark, wx, wy)
                assert dark(*probe) == (25, 35, 50)
                cx, cy = wx + margin + radius, wy + title // 2
                click(cx + 2 * pitch, cy)
                symbols(sample('maximized-restore-symbol'), 0, 28 if large else 24, True)
                click(margin + radius + 2 * pitch, (28 if large else 24) + title // 2)
                symbols(sample('restored-controls'), wx, wy)
                click(cx + pitch, cy)
                assert sample('minimized')(*probe) != (25, 35, 50)
                key('meta_l-i')
                symbols(sample('reopened'), wx, wy)
                click(cx, cy)
                assert sample('closed')(*probe) != (25, 35, 50)
                key('meta_l-i')
                key('ret')  # switch to light theme
                light = sample('light-controls')
                symbols(light, wx, wy)
                assert light(*probe) == (255, 255, 255)
                assert b'EXCEPTION' not in (vm.output / 'serial.log').read_bytes()
                print(f'PASS {width}x{height}: dark/light symbols, maximize/restore, minimize, close', flush=True)
            finally:
                vm.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/window-controls-preview')
    args = parser.parse_args()
    verify(args.image, args.output)

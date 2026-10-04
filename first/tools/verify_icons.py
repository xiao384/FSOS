"""Capture the real icon family on the desktop, Dock and launcher in QEMU."""
import argparse
import pathlib
import struct
import tempfile
import time
from verify_gui import DesktopVM


def verify(image, output):
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    for width, height in ((640, 480), (1920, 1080)):
        with tempfile.TemporaryDirectory(prefix='icons-', dir=output) as directory:
            fixture = pathlib.Path(directory) / 'icons.img'
            with open(image, 'rb') as src, fixture.open('wb') as dst:
                dst.write(src.read(4 * 1024 * 1024))
                dst.truncate(16 * 1024 * 1024)
            cfg = bytearray(512)
            struct.pack_into('<I', cfg, 0, 0x50434653)
            struct.pack_into('<HHB', cfg, 26, width, height, 32)
            cfg[32:36] = bytes((0xA1, 0, 0, 1))
            with fixture.open('r+b') as dst:
                dst.seek(7020 * 512)
                dst.write(cfg)
            vm = DesktopVM(fixture, output / f'{width}x{height}')
            def key(value):
                vm.key(value)
                time.sleep(1.5)
            def capture(name):
                vm.move(5, height // 2)
                time.sleep(.5)
                assert vm.capture(name) == (width, height)
            try:
                time.sleep(8)
                capture('desktop-dark')
                assert b'FSOS_BOOT_OK' in (vm.output / 'serial.log').read_bytes()
                # Dock launcher and magnification use the same artwork as apps.
                tile, spacing = (48, 14) if height >= 900 else (40, 12)
                dock_h, bottom = (64, 8) if height >= 900 else (56, 6)
                dx = (width - (7 * (tile + spacing) + spacing)) // 2
                vm.move(dx + spacing // 2 + tile // 2, height - bottom - dock_h // 2)
                time.sleep(.6)
                vm.button(True); time.sleep(.6); vm.button(False); time.sleep(1)
                capture('launcher-dark')
                for _ in range(3):
                    key('down')
                capture('launcher-more')
                key('esc')
                key('meta_l')
                for letter in 'editor':
                    vm.key(letter)
                key('ret')
                capture('editor-running')
                key('alt-f4')
                key('meta_l-i'); key('ret'); key('alt-f4')
                capture('desktop-light')
                ppm = vm.output / 'desktop-light.ppm'
                vm.command('screendump', filename=str(ppm), format='ppm')
                header, dimensions, maximum, pixels = ppm.read_bytes().split(b'\n', 3)
                assert header == b'P6' and maximum == b'255'
                assert tuple(map(int, dimensions.split())) == (width, height)
                topbar, font_h = (28, 24) if height >= 900 else (24, 16)
                for index in range(4):
                    ly = topbar + 8 + index * 90 + 86 - font_h - 4
                    white = sum(pixels[(yy * width + xx) * 3:(yy * width + xx) * 3 + 3] == b'\xff\xff\xff'
                                for yy in range(ly, ly + font_h) for xx in range(width - 104, width - 12))
                    assert white > 5, ('Wallpaper label is unreadable', index)
                key('meta_l')
                capture('launcher-light')
                assert b'EXCEPTION' not in (vm.output / 'serial.log').read_bytes()
                print(f'PASS {width}x{height}: boot, desktop/Dock/launcher capture, editor launch, theme change, readable labels', flush=True)
            finally:
                vm.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/icon-runtime-preview')
    args = parser.parse_args()
    verify(args.image, args.output)

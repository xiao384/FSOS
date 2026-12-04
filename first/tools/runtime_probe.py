"""Read-only guest probes used by GUI acceptance tests, never a product API."""
import ctypes
import pathlib
import struct
import subprocess


class App(ctypes.Structure):
    _fields_ = [('name', ctypes.c_uint64)] + [(key, ctypes.c_int32) for key in
        ('x', 'y', 'w', 'h', 'open', 'minimized', 'maximized', 'ox', 'oy', 'ow', 'oh', 'z')] + [
        (key, ctypes.c_uint64) for key in ('draw', 'on_key', 'on_mouse', 'on_tick', 'on_rmouse', 'on_wheel', 'take_dirty')] + [
        (key, ctypes.c_int32) for key in
        ('snap_region', 'fullscreen', 'rx', 'ry', 'rw', 'rh', 'geom_state')]


def fixture(image, target, width=640, height=480):
    """Build a disposable guest disk with an injected display config.

    Size: at least 16 MiB, but always large enough to cover every FSCH blob
    asset (OpenSSH libs/ssh live past LBA 52932, far beyond the old fixed
    16 MiB = 32768-sector fixture — truncation made linux_blob_read fail with
    -EIO and broke `ssh -V` verification).
    """
    target = pathlib.Path(target)
    if target.exists() and target.samefile(image):
        raise ValueError('fixture source and target must be different files')

    def fsch_extent(path):
        """Highest LBA+count used by any FSCH blob, or 0 when absent."""
        try:
            with open(path, 'rb') as f:
                f.seek(30000 * 512)
                hdr = f.read(512)
                if hdr[:4] != b'FSCH':
                    return 0
                count = struct.unpack_from('<I', hdr, 4)[0]
                if not 0 < count <= 256:
                    return 0
                highest = 0
                for i in range(count):
                    byte_off = i * 272
                    sec = 30001 + byte_off // 512
                    off = byte_off % 512
                    f.seek(sec * 512 + off)
                    e = f.read(272)
                    if len(e) < 272:
                        break
                    size, lba, _ = struct.unpack_from('<QII', e, 256)
                    if size > 0:
                        highest = max(highest, lba + (size + 511) // 512)
                return highest
        except (OSError, struct.error):
            return 0

    with open(image, 'rb') as source:
        need_sec = max(32768, fsch_extent(image) + 4096)  # +2048 KiB headroom
        size = int(need_sec) * 512
        with target.open('wb') as dest:
            dest.write(source.read(size))
            dest.truncate(size)
            cfg = bytearray(512)
            struct.pack_into('<I', cfg, 0, 0x50434653)
            struct.pack_into('<HHB', cfg, 26, width, height, 32)
            cfg[32:36] = bytes((0xA1, 0, 0, 0))
            dest.seek(7020 * 512)
            dest.write(cfg)
    return target


class GuestProbe:
    def __init__(self, vm):
        self.vm = vm
        kernel = pathlib.Path(__file__).resolve().parents[1] / 'output' / 'kernel.exe'
        lines = subprocess.check_output(['nm', '-n', str(kernel)], text=True).splitlines()
        self.symbols = {}
        for line in lines:
            parts = line.split()
            if len(parts) == 3:
                try:
                    self.symbols.setdefault(parts[2], []).append(int(parts[0], 16))
                except ValueError:
                    pass

    def memory(self, address, count):
        target = self.vm.output / 'probe.bin'
        self.vm.command('pmemsave', val=address, size=count, filename=str(target))
        return target.read_bytes()

    def read(self, symbol, count, offset=0):
        addresses = self.symbols[symbol]
        assert len(addresses) == 1, ('Ambiguous symbol', symbol)
        return self.memory(addresses[0] + offset, count)

    def integer(self, symbol):
        return struct.unpack('<i', self.read(symbol, 4))[0]

    def app(self, index):
        return App.from_buffer_copy(self.read('g_app', ctypes.sizeof(App), index * ctypes.sizeof(App)))

    def pins(self):
        config = self.read('g_cfg', 512)
        if config[36] == 0xD1:
            return list(config[38:38 + config[37]])
        return [6, 5, 8, 4, 3]

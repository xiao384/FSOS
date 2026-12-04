"""Boot the native network driver against three real device emulations."""
import argparse
import pathlib
import time
from runtime_probe import fixture
from verify_gui import DesktopVM
from verify_connectivity import wait_for


def verify(image, output):
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    disk = fixture(image, output / 'test-only.img')
    for model in ('e1000', 'e1000-82545em', 'e1000e', 'none'):
        args = ['-nic', 'none'] if model == 'none' else [
            '-netdev', 'user,id=u0', '-device', f'{model},netdev=u0']
        vm = DesktopVM(disk, output / model, extra_args=args)
        serial = vm.output / 'serial.log'
        try:
            wait_for(lambda: serial.exists() and b'FSOS_BOOT_OK' in serial.read_bytes(), f'{model}: boot failed')
            if model == 'none':
                time.sleep(2)
                assert b'net unavailable (no NIC)' in serial.read_bytes()
                assert b'net: DHCP bound' not in serial.read_bytes()
            else:
                wait_for(lambda: b'net: DHCP bound ip=' in serial.read_bytes(), f'{model}: DHCP failed')
                wait_for(lambda: b'OK rtt=' in serial.read_bytes(), f'{model}: gateway ping failed')
            assert b'EXCEPTION' not in serial.read_bytes()
            print(f'PASS {model}: boot, ' + ('explicit no-adapter state' if model == 'none' else 'DHCP, gateway ping'), flush=True)
        finally:
            vm.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/network-device-runtime')
    args = parser.parse_args()
    verify(args.image, args.output)

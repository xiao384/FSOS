"""Boot snapshot: real e1000/DHCP/HTTP plus an explicitly simulated H4 radio.

Never scans or pairs physical Bluetooth devices. The Windows API itself is
covered separately; this checks the guest/bridge/UI boundary.
"""
import argparse
import http.server
import pathlib
import threading
import time

from verify_gui import DesktopVM
from windows_bluetooth import BluetoothBridge, Device, Radio


def wait_for(predicate, message, timeout=25):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if predicate():
            return
        time.sleep(.2)
    raise AssertionError(message)


class TestRadio:
    def __init__(self):
        self.scans = 0
        self.pairs = 0

    def probe(self):
        return Radio(0x112233445566, 'TEST ONLY radio')

    def devices(self, **kwargs):
        self.scans += 1
        return [Device(0xAABBCCDDEEFF, 'TEST ONLY keyboard', 0x540)]

    def pair(self, address):
        assert address == 0xAABBCCDDEEFF
        self.pairs += 1
        return 0


def verify(image, output):
    output = pathlib.Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    requests = []
    body = b'FSOS real HTTP transport verified.\n'

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append(self.path)
            self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    server = http.server.HTTPServer(('127.0.0.1', 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    radio = TestRadio()
    bridge = BluetoothBridge(backend=radio).start()
    vm = None
    try:
        vm = DesktopVM(image, output, extra_args=[
            '-nic', 'user,model=e1000', '-serial', f'tcp:127.0.0.1:{bridge.port}'])
        serial = output / 'serial.log'
        wait_for(lambda: serial.exists() and b'FSOS_BOOT_OK' in serial.read_bytes(), 'Guest failed to boot')
        wait_for(lambda: b'net: DHCP bound ip=' in serial.read_bytes(), 'DHCP did not bind')
        wait_for(lambda: b'net: ping gw ' in serial.read_bytes(), 'Gateway ICMP self-test did not finish')
        time.sleep(3)
        assert radio.scans == radio.pairs == 0, 'Startup must not discover or pair'

        def key(k):
            vm.key(k)
            time.sleep(.4)

        def command(text):
            names = {':': 'shift-semicolon', '/': 'slash', '-': 'minus'}
            for char in text:
                if char in names:
                    vm.key(names[char])
                else:
                    vm.type_text(char)
            key('ret')

        key('meta_l-i')
        for _ in range(3):
            key('tab')
        vm.capture('network-address')
        key('ret')
        vm.capture('network-disabled')
        key('ret')
        time.sleep(3)
        vm.capture('network-reenabled')
        for _ in range(5):
            key('tab')
        vm.capture('bluetooth-ready-test-radio')
        key('right')
        key('ret')
        wait_for(lambda: radio.scans == 1, 'Settings did not request inquiry')
        time.sleep(2)
        vm.capture('bluetooth-discovered-test-device')
        key('right')
        key('ret')
        wait_for(lambda: radio.pairs == 1, 'Settings did not request explicit pairing')
        time.sleep(1)
        vm.capture('bluetooth-paired-test-device')
        key('alt-f4')
        vm.launch('terminal')
        time.sleep(2)
        command(f'wget http://10.0.2.2:{server.server_port}/probe.txt')
        wait_for(lambda: '/probe.txt' in requests, 'Guest never requested real HTTP data')
        time.sleep(3)
        vm.capture('http-download')
        command('cat probe.txt')
        vm.capture('http-body')
        assert b'EXCEPTION' not in serial.read_bytes(), 'Kernel exception'
        print('PASS: QEMU e1000 DHCP, gateway ICMP, local HTTP request, settings off/on; simulated H4 inquiry/pairing', flush=True)
    finally:
        if vm:
            vm.close()
        bridge.close()
        server.shutdown()
        server.server_close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    parser.add_argument('--output', default='build/connectivity-runtime')
    args = parser.parse_args()
    verify(args.image, args.output)

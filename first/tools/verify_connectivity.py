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
from runtime_probe import GuestProbe, fixture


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

    def pair(self, device):
        assert device.address == 0xAABBCCDDEEFF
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
        disk = fixture(image, output / 'test-only.img')
        vm = DesktopVM(disk, output, extra_args=[
            '-netdev', 'user,id=u0', '-device', 'e1000,id=nic0,netdev=u0',
            '-serial', f'tcp:127.0.0.1:{bridge.port}'])
        serial = output / 'serial.log'
        wait_for(lambda: serial.exists() and b'FSOS_BOOT_OK' in serial.read_bytes(), 'Guest failed to boot')
        wait_for(lambda: b'net: DHCP bound ip=' in serial.read_bytes(), 'DHCP did not bind')
        wait_for(lambda: b'net: ping gw ' in serial.read_bytes(), 'Gateway ICMP self-test did not finish')
        time.sleep(3)
        vm.capture('desktop')
        probe = GuestProbe(vm)
        assert radio.scans == radio.pairs == 0, 'Startup must not discover or pair'

        def key(k):
            vm.key(k)
            time.sleep(.7)

        def click(x, y):
            vm.move(x, y)
            time.sleep(.4)
            vm.button(True)
            time.sleep(.4)
            vm.button(False)
            time.sleep(.7)

        def command(text):
            names = {':': 'shift-semicolon', '/': 'slash', '-': 'minus'}
            for char in text:
                if char in names:
                    vm.key(names[char])
                else:
                    vm.type_text(char)
            key('ret')

        # Open Settings from its pinned Dock icon, then select exact categories.
        click(476, 446)
        wait_for(lambda: probe.app(3).open, 'Settings did not open')
        time.sleep(1)
        a = probe.app(3)
        x, y = a.x + 10, a.y + 32 + 8
        vm.capture('settings-open')
        click(x + 25, y + 8 + 3 * 28 + 5)
        wait_for(lambda: probe.integer('g_category') == 3, 'Network category did not open')
        vm.capture('network-address')
        key('ret')
        vm.capture('network-disabled')
        key('ret')
        time.sleep(3)
        vm.capture('network-reenabled')
        click(x + 25, y + 8 + 8 * 28 + 5)
        wait_for(lambda: probe.integer('g_category') == 8, 'Bluetooth category did not open')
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
        # The dedicated Dock terminal shortcut starts the native ring3 app.
        click(366, 446)
        wait_for(lambda: any(probe.app(i).open for i in range(13, 17)), 'Terminal did not open')
        time.sleep(1)
        command('ifconfig')
        wait_for(lambda: b'DHCP: bound' in probe.read('g_net_service_output', 4096),
                 'Terminal did not receive network status')
        time.sleep(1)
        vm.capture('terminal-network-status')
        command('ping 10.0.2.2')
        wait_for(lambda: b'Reply from 10.0.2.2:' in probe.read('g_net_service_output', 4096),
                 'Terminal gateway ping failed')
        time.sleep(1)
        vm.capture('terminal-gateway-ping')
        command(f'wget http://10.0.2.2:{server.server_port}/probe.txt')
        wait_for(lambda: '/probe.txt' in requests, 'Guest never requested real HTTP data')
        wait_for(lambda: probe.read('g_net_service_output', len(body)) == body and
                 not probe.integer('g_net_service_busy'), 'HTTP body did not reach the guest')
        time.sleep(3)
        vm.capture('http-download')
        vm.capture('http-body')
        vm.command('set_link', name='nic0', up=False)
        time.sleep(1)
        command('ifconfig')
        wait_for(lambda: b'Link: down' in probe.read('g_net_service_output', 4096),
                 'Disconnected cable status did not reach the terminal')
        vm.capture('cable-disconnected')
        command(f'wget http://10.0.2.2:{server.server_port}/offline.txt')
        assert '/offline.txt' not in requests, 'Disconnected adapter sent HTTP request'
        vm.command('set_link', name='nic0', up=True)
        time.sleep(3)
        command(f'wget http://10.0.2.2:{server.server_port}/reconnected.txt')
        wait_for(lambda: '/reconnected.txt' in requests, 'Cable reconnection did not restore DHCP/HTTP')
        wait_for(lambda: probe.read('g_net_service_output', len(body)) == body and
                 not probe.integer('g_net_service_busy'), 'Reconnected HTTP body did not reach the guest')
        time.sleep(2)
        vm.capture('cable-reconnected-http')
        assert b'EXCEPTION' not in serial.read_bytes(), 'Kernel exception'
        print('PASS: QEMU e1000 DHCP, terminal gateway ICMP and HTTP body, cable disconnect/reconnect, settings off/on; simulated H4 inquiry/pairing', flush=True)
    except Exception:
        if vm:
            vm.capture('failure')
        raise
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

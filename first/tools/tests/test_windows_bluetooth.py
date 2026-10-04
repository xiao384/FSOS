"""Host bridge contracts; no real nearby-device scan or pairing is performed."""
import ctypes
import os
import socket
import struct
import sys
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import windows_bluetooth as bt


def wait_for(predicate, timeout=2):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if predicate():
            return
        time.sleep(0.005)
    raise AssertionError("Timed out waiting for bridge result")


class FakeBackend:
    def __init__(self):
        self.probe = Mock(return_value=bt.Radio(0x112233445566, "test adapter"))
        self.devices = Mock(return_value=[bt.Device(0xABCDEF112233, "蓝牙耳机", 0x240404, True, False)])
        self.pair = Mock(return_value=0)


class ProtocolTests(unittest.TestCase):
    def setUp(self):
        self.backend = FakeBackend()
        self.packets = []
        self.session = bt.H4Session(self.backend, self.packets.append)

    def tearDown(self):
        self.session.close()

    def scan(self):
        self.session.command(0x0401, b"\x33\x8b\x9e\x04\x00")
        wait_for(lambda: not self.session.worker_busy)

    def test_start_and_reset_do_not_scan_or_pair(self):
        self.backend.probe.assert_not_called()
        self.session.command(0x0C03)
        self.session.command(0x1009)
        self.backend.devices.assert_not_called()
        self.backend.pair.assert_not_called()
        self.assertEqual(self.packets[0], bt.complete(0x0C03))
        self.assertEqual(self.packets[1][-6:], b"\x66\x55\x44\x33\x22\x11")

    def test_fragmented_and_multiple_commands(self):
        self.session.feed(b"\xff\x01\x03")
        self.assertEqual(self.packets, [])
        self.session.feed(b"\x0c\x00\x01\x00\xfc\x00")
        self.assertEqual(self.packets, [bt.complete(0x0C03), bt.complete(0xFC00, 0, b"FSW1\x01")])

    def test_missing_radio_and_unknown_command_never_fake_success(self):
        self.backend.probe.side_effect = bt.BluetoothError(259, "No radio")
        self.session.command(0x0C03)
        self.session.command(0x1009)
        self.session.command(0xFFFF)
        self.assertEqual([p[6] for p in self.packets], [3, 3, 1])

    def test_bad_parameters_do_not_start_hardware_operations(self):
        self.session.command(0x0401, b"\x33\x8b\x9e\x00\x00")
        self.session.command(0x0401, b"\x33\x8b\x9e\x31\x00")
        self.session.command(0x0401, b"x")
        self.session.command(0xFC01, b"x")
        self.backend.devices.assert_not_called()
        self.backend.pair.assert_not_called()
        self.assertEqual(len(self.packets), 4)

    def test_real_backend_results_encoded_without_synthetic_rssi(self):
        self.scan()
        self.backend.devices.assert_called_once_with(inquiry=True, duration=4)
        packet = self.packets[1]
        self.assertEqual(packet[:4], b"\x04\x2f\xff\x01")
        self.assertEqual(packet[4:10], b"\x33\x22\x11\xef\xcd\xab")
        self.assertEqual(packet[12:15], b"\x04\x04\x24")
        self.assertEqual(packet[17], 127)
        self.assertIn("蓝牙耳机".encode(), packet[18:])
        self.assertIn(b"\x04\xffFS\x01", packet)
        self.assertEqual(self.packets[-1], bt.event(1, b"\x00"))

    def test_empty_scan_and_scan_failure_are_distinct(self):
        self.backend.devices.return_value = []
        self.scan()
        self.assertEqual(self.packets[-1], bt.event(1, b"\x00"))
        self.backend.devices.side_effect = bt.BluetoothError(5, "Access denied")
        self.scan()
        self.assertEqual(self.packets[-1], bt.event(1, b"\x03"))
        self.assertFalse(any(p[1] == 0x2F for p in self.packets))

    def test_cancel_drops_late_results_and_disallows_overlapping_inquiry(self):
        release = threading.Event()
        started = threading.Event()
        def blocking(**kwargs):
            started.set()
            release.wait(2)
            return [bt.Device(123, "late device")]
        self.backend.devices.side_effect = blocking
        try:
            self.session.command(0x0401, b"\x33\x8b\x9e\x04\x00")
            self.assertTrue(started.wait(1))
            self.session.command(0x0402)
            self.session.command(0x0401, b"\x33\x8b\x9e\x04\x00")
            self.assertEqual(self.packets[-1], bt.command_status(0x0401, 0x0C))
            count = len(self.packets)
            release.set()
            wait_for(lambda: not self.session.worker_busy)
            self.assertEqual(len(self.packets), count)
            self.assertEqual(self.session.known, {})
        finally:
            release.set()

    def test_pair_requires_explicit_known_address_and_propagates_user_cancel(self):
        address = self.backend.devices.return_value[0].address.to_bytes(6, "little")
        self.session.command(0xFC01, address)
        self.backend.pair.assert_not_called()
        self.assertEqual(self.packets[-1], bt.command_status(0xFC01, 2))
        self.scan()
        self.backend.pair.return_value = 1223
        self.session.command(0xFC01, address)
        wait_for(lambda: not self.session.pair_busy)
        self.assertEqual(self.packets[-2], bt.command_status(0xFC01))
        self.assertEqual(self.packets[-1], bt.complete(0xFC01, 5, struct.pack("<I", 1223)))

    def test_pair_success_is_only_windows_confirmed(self):
        self.scan()
        address = self.backend.devices.return_value[0].address.to_bytes(6, "little")
        self.session.command(0xFC01, address)
        wait_for(lambda: not self.session.pair_busy)
        self.backend.pair.assert_called_once()
        self.assertEqual(self.packets[-1], bt.complete(0xFC01, 0, b"\0" * 4))

    def test_long_unicode_name_has_valid_utf8_and_fixed_packet_length(self):
        packet = bt.inquiry_result(bt.Device(1, "测" * 200))
        self.assertEqual(len(packet), 258)
        self.assertEqual(packet[19], 8)  # shortened local name
        packet[20:19 + packet[18]].decode("utf-8")

    def test_status_probes_adapter_without_disclosing_address_or_device_cache(self):
        report = bt.status(self.backend)
        self.assertTrue(report["available"])
        self.assertFalse(report["native_usb_driver"])
        self.assertFalse(report["automatic_inquiry"])
        self.backend.devices.assert_not_called()
        self.assertNotIn("address", report)


class TransportTests(unittest.TestCase):
    def test_loopback_roundtrip_and_shutdown(self):
        backend = FakeBackend()
        bridge = bt.BluetoothBridge(backend).start()
        try:
            with socket.create_connection(("127.0.0.1", bridge.port), timeout=2) as client:
                client.sendall(b"\x01\x03\x0c\x00")
                self.assertEqual(client.recv(32), bt.complete(0x0C03))
                backend.devices.assert_not_called()
        finally:
            bridge.close()
        self.assertFalse(bridge.thread.is_alive())

    def test_no_nonloopback_or_remote_pipe_endpoint(self):
        with self.assertRaises(ValueError):
            bt.BluetoothBridge(FakeBackend(), host="0.0.0.0")
        for name in (r"\\server\pipe\fsos", r"\\.\pipe\folder\fsos", "fsos"):
            with self.assertRaises(ValueError):
                bt.WindowsPipe(name, threading.Event())

    @unittest.skipUnless(os.name == "nt", "Windows named pipe transport")
    def test_named_pipe_roundtrip_reconnect_and_cancelled_accept(self):
        # Fake Bluetooth backend; only our private local pipe is accessed.
        name = rf"\\.\pipe\fsos-bt-test-{os.getpid()}-{time.monotonic_ns()}"
        bridge = bt.BluetoothBridge(FakeBackend(), pipe_name=name).start()
        k = ctypes.WinDLL("kernel32", use_last_error=True)
        bt._function(k, "CreateFileW", [ctypes.c_wchar_p, bt.DWORD, bt.DWORD, bt.HANDLE,
                                      bt.DWORD, bt.DWORD, bt.HANDLE], bt.HANDLE)
        bt._function(k, "WriteFile", [bt.HANDLE, bt.HANDLE, bt.DWORD, ctypes.POINTER(bt.DWORD), bt.HANDLE], bt.BOOL)
        bt._function(k, "ReadFile", [bt.HANDLE, bt.HANDLE, bt.DWORD, ctypes.POINTER(bt.DWORD), bt.HANDLE], bt.BOOL)
        bt._function(k, "CloseHandle", [bt.HANDLE], bt.BOOL)
        try:
            for _ in range(2):
                handle = None
                for attempt in range(100):
                    handle = k.CreateFileW(name, 0xC0000000, 0, None, 3, 0, None)
                    if handle != ctypes.c_void_p(-1).value:
                        break
                    time.sleep(0.01)
                self.assertNotEqual(handle, ctypes.c_void_p(-1).value)
                try:
                    count = bt.DWORD()
                    packet = ctypes.create_string_buffer(b"\x01\x03\x0c\x00")
                    self.assertTrue(k.WriteFile(handle, packet, 4, ctypes.byref(count), None))
                    reply = ctypes.create_string_buffer(32)
                    self.assertTrue(k.ReadFile(handle, reply, 32, ctypes.byref(count), None))
                    self.assertEqual(reply.raw[:count.value], bt.complete(0x0C03))
                finally:
                    k.CloseHandle(handle)
                time.sleep(0.05)
        finally:
            bridge.close()
        self.assertFalse(bridge.thread.is_alive())

    def test_windows_structure_layouts_match_sdk(self):
        self.assertEqual(ctypes.sizeof(bt.RadioInfo), 520)
        self.assertEqual(ctypes.sizeof(bt.DeviceInfo), 560)
        self.assertEqual(bt.DeviceInfo.name.offset, 64)
        self.assertEqual(ctypes.sizeof(bt.SearchParams), 32 if ctypes.sizeof(ctypes.c_void_p) == 4 else 40)


if __name__ == "__main__":
    unittest.main()

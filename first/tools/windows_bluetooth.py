#!/usr/bin/env python3
"""Windows classic-Bluetooth host bridge for FSOS H4 on COM2.

This is a host API bridge, not USB passthrough or a native Realtek driver. No
radio power changes, inquiry or authentication occur at startup. Inquiry is
explicit; pairing opens the Windows authentication UI and never supplies a PIN.
BLE, audio and data profiles are not implemented. Windows cached devices can be
returned by an inquiry; their presence is not proof that they are in range.

Win32 contracts: learn.microsoft.com/windows/win32/api/bluetoothapis/
nf-bluetoothapis-bluetoothfindfirstdevice and
nf-bluetoothapis-bluetoothauthenticatedeviceex.
"""
from __future__ import annotations

import argparse
import ctypes as C
import json
import os
import re
import socket
import struct
import threading
import time
from contextlib import contextmanager
from dataclasses import dataclass

DWORD, BOOL, WORD, BYTE, HANDLE = C.c_uint32, C.c_int32, C.c_uint16, C.c_ubyte, C.c_void_p
NAME = WORD * 248  # WCHAR is two bytes even when tests run on Linux.


class RadioParams(C.Structure):
    _fields_ = [("size", DWORD)]


class RadioInfo(C.Structure):
    _fields_ = [("size", DWORD), ("address", C.c_uint64), ("name", NAME),
                ("device_class", DWORD), ("subversion", WORD), ("manufacturer", WORD)]


class DeviceInfo(C.Structure):
    _fields_ = [("size", DWORD), ("address", C.c_uint64), ("device_class", DWORD),
                ("connected", BOOL), ("remembered", BOOL), ("paired", BOOL),
                ("last_seen", WORD * 8), ("last_used", WORD * 8), ("name", NAME)]


class SearchParams(C.Structure):
    _fields_ = [("size", DWORD), ("authenticated", BOOL), ("remembered", BOOL),
                ("unknown", BOOL), ("connected", BOOL), ("inquiry", BOOL),
                ("timeout", BYTE), ("radio", HANDLE)]


def _name(value):
    return bytes(value).decode("utf-16-le", errors="replace").split("\0", 1)[0]


def _function(dll, name, args, result):
    fn = getattr(dll, name)
    fn.argtypes, fn.restype = args, result
    return fn


class BluetoothError(OSError):
    def __init__(self, code, operation):
        self.code = int(code)
        super().__init__(self.code, operation)


@dataclass(frozen=True)
class Radio:
    address: int
    name: str


@dataclass(frozen=True)
class Device:
    address: int
    name: str = ""
    device_class: int = 0
    paired: bool = False
    connected: bool = False


class WindowsBluetoothBackend:
    """Every operation owns its radio/enumeration handles, including failures."""
    def __init__(self):
        if os.name != "nt":
            raise BluetoothError(50, "Windows Bluetooth APIs require Windows")
        self.bt = C.WinDLL("bthprops.cpl", use_last_error=True)
        self.kernel = C.WinDLL("kernel32", use_last_error=True)
        _function(self.kernel, "CloseHandle", [HANDLE], BOOL)
        _function(self.bt, "BluetoothFindFirstRadio", [C.POINTER(RadioParams), C.POINTER(HANDLE)], HANDLE)
        _function(self.bt, "BluetoothFindRadioClose", [HANDLE], BOOL)
        _function(self.bt, "BluetoothGetRadioInfo", [HANDLE, C.POINTER(RadioInfo)], DWORD)
        _function(self.bt, "BluetoothFindFirstDevice", [C.POINTER(SearchParams), C.POINTER(DeviceInfo)], HANDLE)
        _function(self.bt, "BluetoothFindNextDevice", [HANDLE, C.POINTER(DeviceInfo)], BOOL)
        _function(self.bt, "BluetoothFindDeviceClose", [HANDLE], BOOL)
        _function(self.bt, "BluetoothGetDeviceInfo", [HANDLE, C.POINTER(DeviceInfo)], DWORD)
        _function(self.bt, "BluetoothAuthenticateDeviceEx", [HANDLE, HANDLE, C.POINTER(DeviceInfo), HANDLE, C.c_int], DWORD)

    @contextmanager
    def _radio(self):
        params = RadioParams(C.sizeof(RadioParams))
        radio = HANDLE()
        find = self.bt.BluetoothFindFirstRadio(C.byref(params), C.byref(radio))
        if not find:
            raise BluetoothError(C.get_last_error(), "No accessible Windows Bluetooth radio")
        try:
            self.bt.BluetoothFindRadioClose(find)
            yield radio
        finally:
            self.kernel.CloseHandle(radio)

    def probe(self):
        with self._radio() as radio:
            info = RadioInfo()
            info.size = C.sizeof(info)
            code = self.bt.BluetoothGetRadioInfo(radio, C.byref(info))
            if code:
                raise BluetoothError(code, "BluetoothGetRadioInfo failed")
            return Radio(info.address, _name(info.name))

    def devices(self, *, inquiry=False, duration=4):
        if not 1 <= duration <= 48:
            raise BluetoothError(87, "Inquiry length must be 1..48 units of 1.28 seconds")
        with self._radio() as radio:
            params = SearchParams(C.sizeof(SearchParams), 1, 1, 1, 1, int(inquiry), duration, radio)
            info = DeviceInfo()
            info.size = C.sizeof(info)
            find = self.bt.BluetoothFindFirstDevice(C.byref(params), C.byref(info))
            if not find:
                code = C.get_last_error()
                if code == 259:  # ERROR_NO_MORE_ITEMS: genuine empty result.
                    return []
                raise BluetoothError(code, "BluetoothFindFirstDevice failed")
            result = []
            try:
                while True:
                    result.append(Device(info.address, _name(info.name), info.device_class,
                                         bool(info.paired), bool(info.connected)))
                    if len(result) >= 16:
                        break
                    info.size = C.sizeof(info)
                    if not self.bt.BluetoothFindNextDevice(find, C.byref(info)):
                        code = C.get_last_error()
                        if code != 259:
                            raise BluetoothError(code, "BluetoothFindNextDevice failed")
                        break
            finally:
                self.bt.BluetoothFindDeviceClose(find)
            return result

    def pair(self, device):
        with self._radio() as radio:
            info = DeviceInfo()
            info.size, info.address = C.sizeof(info), device.address
            code = self.bt.BluetoothGetDeviceInfo(radio, C.byref(info))
            if code:
                raise BluetoothError(code, "Device is no longer in the Windows cache")
            if info.paired:
                return 0  # Windows confirms an existing bond, not a simulated success.
            # NULL OOB data + no callback => Windows confirmation UI. Never inject PINs.
            return int(self.bt.BluetoothAuthenticateDeviceEx(None, radio, C.byref(info), None, 3))


def event(code, payload=b""):
    return bytes((4, code, len(payload))) + payload


def complete(opcode, status=0, payload=b""):
    return event(0x0E, struct.pack("<BHB", 1, opcode, status) + payload)


def command_status(opcode, status=0):
    return event(0x0F, struct.pack("<BBH", status, 1, opcode))


def inquiry_result(device):
    raw_name = device.name.encode("utf-8", errors="replace")
    name = raw_name[:220].decode("utf-8", errors="ignore").encode("utf-8")
    ad = bytes((len(name) + 1, 9 if len(name) == len(raw_name) else 8)) + name if name else b""
    # Private host metadata; this is not transmitted as an over-the-air advertisement.
    flags = int(device.paired) | (int(device.connected) << 1)
    ad += bytes((4, 0xFF)) + b"FS" + bytes((flags,))
    header = b"\x01" + device.address.to_bytes(6, "little") + b"\x01\x00"
    header += (device.device_class & 0xFFFFFF).to_bytes(3, "little") + b"\x00\x00\x7f"
    return event(0x2F, header + ad.ljust(240, b"\x00"))


class H4Session:
    """One guest. Windows blocking calls run outside the command receive thread."""
    def __init__(self, backend, send):
        self.backend, self.send = backend, send
        self.buffer = bytearray()
        self.lock = threading.RLock()
        self.generation = 0
        self.closed = self.scanning = self.worker_busy = self.pair_busy = False
        self.known = {}

    def close(self):
        with self.lock:
            self.closed, self.scanning = True, False
            self.generation += 1

    def _emit(self, packet):
        if not self.closed:
            try:
                self.send(packet)
            except OSError:
                self.close()

    def feed(self, data):
        self.buffer.extend(data)
        while self.buffer:
            if self.buffer[0] != 1:
                del self.buffer[0]  # H4 command packets only; resync bounded input.
                continue
            if len(self.buffer) < 4 or len(self.buffer) < 4 + self.buffer[3]:
                return
            opcode = int.from_bytes(self.buffer[1:3], "little")
            size = self.buffer[3]
            params = bytes(self.buffer[4:4 + size])
            del self.buffer[:4 + size]
            self.command(opcode, params)

    def command(self, opcode, params=b""):
        with self.lock:
            if self.closed:
                return
            lengths = {0x0C03: 0, 0x1009: 0, 0x0401: 5, 0x0402: 0, 0xFC00: 0, 0xFC01: 6}
            if opcode not in lengths:
                self._emit(complete(opcode, 1))
                return
            if len(params) != lengths[opcode]:
                self._emit(complete(opcode, 0x12))
                return
            if opcode == 0xFC00:
                self._emit(complete(opcode, 0, b"FSW1\x01"))
                return
            if opcode == 0x0402:
                self.generation += 1
                self.scanning = False
                self._emit(complete(opcode))
                return
            if opcode in (0x0C03, 0x1009):
                if opcode == 0x0C03:
                    self.generation += 1
                    self.scanning = False
                    self.known.clear()
                try:
                    radio = self.backend.probe()
                    self._emit(complete(opcode, 0, radio.address.to_bytes(6, "little") if opcode == 0x1009 else b""))
                except OSError:
                    self._emit(complete(opcode, 3))
                return
            if self.worker_busy or self.pair_busy:
                self._emit(command_status(opcode, 0x0C))
                return
            if opcode == 0x0401:
                if params[:3] not in (b"\x33\x8b\x9e", b"\x00\x8b\x9e") or not 1 <= params[3] <= 48:
                    self._emit(command_status(opcode, 0x12))
                    return
                self.scanning = self.worker_busy = True
                self.generation += 1
                self._emit(command_status(opcode))
                threading.Thread(target=self._inquire, args=(self.generation, params[3], params[4]), daemon=True).start()
            else:
                device = self.known.get(int.from_bytes(params, "little"))
                if device is None:
                    self._emit(command_status(opcode, 0x02))
                    return
                self.pair_busy = True
                self._emit(command_status(opcode))
                threading.Thread(target=self._pair, args=(self.generation, device), daemon=True).start()

    def _inquire(self, generation, duration, max_results):
        try:
            devices = self.backend.devices(inquiry=True, duration=duration)
            status = 0
        except OSError:
            devices, status = [], 3
        with self.lock:
            self.worker_busy = False
            if self.closed or generation != self.generation:
                return
            for device in devices[:min(max_results or 16, 16)]:
                self.known[device.address] = device
                self._emit(inquiry_result(device))
            self.scanning = False
            self._emit(event(1, bytes((status,))))

    def _pair(self, generation, device):
        try:
            code = self.backend.pair(device)
        except OSError as exc:
            code = getattr(exc, "code", 1)
        with self.lock:
            self.pair_busy = False
            if not self.closed and generation == self.generation:
                self._emit(complete(0xFC01, 0 if code == 0 else 5, struct.pack("<I", code)))


class BluetoothBridge:
    """Loopback TCP transport, with an optional current-user-only Windows pipe."""
    def __init__(self, backend=None, host="127.0.0.1", port=0, pipe_name=None):
        if host != "127.0.0.1":
            raise ValueError("Bluetooth bridge only binds 127.0.0.1")
        self.backend = backend if backend is not None else WindowsBluetoothBackend()
        self.host, self.port, self.pipe_name = host, port, pipe_name
        self.stop = threading.Event()
        self.listener = self.connection = self.session = self.thread = self.pipe = None

    def start(self):
        if self.thread:
            raise RuntimeError("Bridge already started")
        if self.pipe_name:
            self.pipe = WindowsPipe(self.pipe_name, self.stop)
        else:
            self.listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            try:
                if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
                    self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
                self.listener.bind((self.host, self.port))
                self.listener.listen(1)
                self.listener.settimeout(0.2)
                self.port = self.listener.getsockname()[1]
            except BaseException:
                self.listener.close()
                raise
        self.thread = threading.Thread(target=self._run, name="fsos-bluetooth-host", daemon=True)
        self.thread.start()
        return self

    def _run(self):
        try:
            while not self.stop.is_set():
                try:
                    if self.pipe:
                        self.pipe.connect()
                        connection = self.pipe
                    else:
                        connection, _ = self.listener.accept()
                        connection.settimeout(0.2)
                    self.connection = connection
                    self.session = H4Session(self.backend, connection.sendall)
                    while not self.stop.is_set():
                        try:
                            data = connection.recv(1024)
                        except socket.timeout:
                            continue
                        if not data:
                            break
                        self.session.feed(data)
                except socket.timeout:
                    continue
                except OSError:
                    if self.stop.is_set():
                        break
                finally:
                    if self.session:
                        self.session.close()
                        self.session = None
                    if self.connection:
                        if self.pipe:
                            self.pipe.disconnect()
                        else:
                            self.connection.close()
                        self.connection = None
        finally:
            if self.pipe:
                self.pipe.close()

    def close(self):
        self.stop.set()
        if self.session:
            self.session.close()
        if self.connection and not self.pipe:
            try:
                self.connection.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        if self.listener:
            self.listener.close()
        if self.thread:
            self.thread.join(2)


class SecurityAttributes(C.Structure):
    _fields_ = [("length", DWORD), ("descriptor", HANDLE), ("inherit", BOOL)]


class Overlapped(C.Structure):
    _fields_ = [("internal", C.c_size_t), ("internal_high", C.c_size_t),
                ("offset", DWORD), ("offset_high", DWORD), ("event", HANDLE)]


class WindowsPipe:
    """Byte-mode pipe, explicit user SID DACL, remote clients rejected.

    Overlapped I/O is cancelled on shutdown and drained before its memory or
    handles are released. ERROR_PIPE_CONNECTED is a valid completed connection.
    """
    def __init__(self, name, stop):
        if not re.fullmatch(r"\\\\\.\\pipe\\[A-Za-z0-9_.-]{1,100}", name):
            raise ValueError("Use a local pipe such as \\\\.\\pipe\\fsos-bluetooth")
        if os.name != "nt":
            raise BluetoothError(50, "Named pipes require Windows")
        self.stop, self.handle = stop, None
        self.k = C.WinDLL("kernel32", use_last_error=True)
        self.a = C.WinDLL("advapi32", use_last_error=True)
        for method, args, result in (
            ("CloseHandle", [HANDLE], BOOL), ("LocalFree", [HANDLE], HANDLE),
            ("GetCurrentProcess", [], HANDLE),
            ("CreateNamedPipeW", [C.c_wchar_p, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, C.POINTER(SecurityAttributes)], HANDLE),
            ("CreateEventW", [HANDLE, BOOL, BOOL, C.c_wchar_p], HANDLE),
            ("ConnectNamedPipe", [HANDLE, C.POINTER(Overlapped)], BOOL),
            ("DisconnectNamedPipe", [HANDLE], BOOL),
            ("ReadFile", [HANDLE, HANDLE, DWORD, C.POINTER(DWORD), C.POINTER(Overlapped)], BOOL),
            ("WriteFile", [HANDLE, HANDLE, DWORD, C.POINTER(DWORD), C.POINTER(Overlapped)], BOOL),
            ("WaitForSingleObject", [HANDLE, DWORD], DWORD),
            ("GetOverlappedResult", [HANDLE, C.POINTER(Overlapped), C.POINTER(DWORD), BOOL], BOOL),
            ("CancelIoEx", [HANDLE, C.POINTER(Overlapped)], BOOL),
        ):
            _function(self.k, method, args, result)
        _function(self.a, "OpenProcessToken", [HANDLE, DWORD, C.POINTER(HANDLE)], BOOL)
        _function(self.a, "GetTokenInformation", [HANDLE, DWORD, HANDLE, DWORD, C.POINTER(DWORD)], BOOL)
        _function(self.a, "ConvertSidToStringSidW", [HANDLE, C.POINTER(C.c_wchar_p)], BOOL)
        _function(self.a, "ConvertStringSecurityDescriptorToSecurityDescriptorW", [C.c_wchar_p, DWORD, C.POINTER(HANDLE), C.POINTER(DWORD)], BOOL)
        descriptor = self._user_descriptor()
        try:
            attrs = SecurityAttributes(C.sizeof(SecurityAttributes), descriptor, 0)
            # DUPLEX | OVERLAPPED | FIRST_PIPE_INSTANCE, BYTE | REJECT_REMOTE_CLIENTS.
            self.handle = self.k.CreateNamedPipeW(name, 0x40080003, 0x08, 1, 65536, 4096, 0, C.byref(attrs))
            if self.handle == C.c_void_p(-1).value:
                self.handle = None
                raise C.WinError(C.get_last_error())
        finally:
            self.k.LocalFree(descriptor)

    def _user_descriptor(self):
        token, sid_text, descriptor = HANDLE(), C.c_wchar_p(), HANDLE()
        if not self.a.OpenProcessToken(self.k.GetCurrentProcess(), 8, C.byref(token)):
            raise C.WinError(C.get_last_error())
        try:
            size = DWORD()
            self.a.GetTokenInformation(token, 1, None, 0, C.byref(size))
            buf = C.create_string_buffer(size.value)
            if not self.a.GetTokenInformation(token, 1, buf, len(buf), C.byref(size)):
                raise C.WinError(C.get_last_error())
            sid = C.cast(buf, C.POINTER(HANDLE))[0]
            if not self.a.ConvertSidToStringSidW(sid, C.byref(sid_text)):
                raise C.WinError(C.get_last_error())
            # No Everyone/anonymous/admin wildcard. VMware must run as this user.
            if not self.a.ConvertStringSecurityDescriptorToSecurityDescriptorW(
                    "D:P(A;;GA;;;" + sid_text.value + ")", 1, C.byref(descriptor), None):
                raise C.WinError(C.get_last_error())
            return descriptor
        finally:
            if sid_text:
                self.k.LocalFree(C.cast(sid_text, HANDLE))
            self.k.CloseHandle(token)

    def _io(self, fn, *args, connecting=False):
        ov = Overlapped()
        ov.event = self.k.CreateEventW(None, 1, 0, None)
        if not ov.event:
            raise C.WinError(C.get_last_error())
        count = DWORD()
        try:
            ok = fn(self.handle, *args, C.byref(ov))
            error = 0 if ok else C.get_last_error()
            if connecting and error == 535:  # ERROR_PIPE_CONNECTED, raced client.
                return 0
            if not ok and error != 997:
                raise C.WinError(error)
            if not ok:
                while self.k.WaitForSingleObject(ov.event, 50) == 258:
                    if self.stop.is_set():
                        self.k.CancelIoEx(self.handle, C.byref(ov))
                        self.k.GetOverlappedResult(self.handle, C.byref(ov), C.byref(count), 1)
                        raise BluetoothError(995, "Bridge stopped")
            if not self.k.GetOverlappedResult(self.handle, C.byref(ov), C.byref(count), 0):
                raise C.WinError(C.get_last_error())
            return count.value
        finally:
            self.k.CloseHandle(ov.event)

    def connect(self):
        self._io(self.k.ConnectNamedPipe, connecting=True)

    def recv(self, size):
        buf = C.create_string_buffer(size)
        count = DWORD()
        n = self._io(self.k.ReadFile, buf, size, C.byref(count))
        return buf.raw[:n]

    def sendall(self, data):
        buf = C.create_string_buffer(data)
        count = DWORD()
        if self._io(self.k.WriteFile, buf, len(data), C.byref(count)) != len(data):
            raise BluetoothError(29, "Incomplete pipe write")

    def disconnect(self):
        self.k.DisconnectNamedPipe(self.handle)

    def close(self):
        if self.handle:
            self.k.CloseHandle(self.handle)
            self.handle = None


def status(backend):
    result = {"transport": "Windows host bridge", "native_usb_driver": False,
              "classic_bluetooth": True, "ble": False, "audio_profiles": False,
              "pairing": "Windows confirmation UI", "automatic_inquiry": False}
    try:
        backend.probe()
        result.update(available=True)
    except OSError as exc:
        result.update(available=False, error=str(exc))
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("status", help="Read local adapter availability; no device scan")
    serve = sub.add_parser("serve", help="Bridge explicit guest commands")
    endpoint = serve.add_mutually_exclusive_group()
    endpoint.add_argument("--port", type=int, default=0)
    endpoint.add_argument("--pipe", help=r"VMware COM2 pipe, e.g. \\.\pipe\fsos-bluetooth")
    args = parser.parse_args(argv)
    try:
        backend = WindowsBluetoothBackend()
        if args.command == "status":
            result = status(backend)
            print(json.dumps(result, ensure_ascii=False))
            return 0 if result["available"] else 1
        bridge = BluetoothBridge(backend, port=args.port, pipe_name=args.pipe).start()
        print(json.dumps({"ready": True, "host": bridge.host, "port": bridge.port,
                          "pipe": bridge.pipe_name, "transport": "Windows host bridge"}), flush=True)
        try:
            while bridge.thread.is_alive():
                time.sleep(0.2)
        except KeyboardInterrupt:
            pass
        finally:
            bridge.close()
        return 0
    except (OSError, ValueError) as exc:
        print(json.dumps({"ready": False, "error": str(exc)}), flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

"""Capture a disposable QEMU desktop session; no writes reach the source image."""
import argparse
import json
import pathlib
import queue
import subprocess
import threading
import time
import struct

from host_platform import detect


class DesktopVM:
    def __init__(self, image, output, allow_reboot=False, extra_args=()):
        self.output = pathlib.Path(output).resolve()
        self.output.mkdir(parents=True, exist_ok=True)
        self.messages = queue.Queue()
        self.width, self.height = 640, 480
        self.stderr = (self.output / "qemu.log").open("wb")
        self.process = subprocess.Popen([
            detect().tools["qemu"], "-drive", "file=" + pathlib.Path(image).resolve().as_posix() + ",format=raw",
            "-snapshot", "-m", "512", "-display", "none", "-qmp", "stdio", "-monitor", "none",
            "-serial", "file:" + str(self.output / "serial.log"), *([] if allow_reboot else ["-no-reboot"]), *extra_args],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.stderr,
            text=True, encoding="utf-8")
        def reader():
            for line in self.process.stdout:
                self.messages.put(json.loads(line))
        threading.Thread(target=reader, daemon=True).start()
        self.messages.get(timeout=10)
        self.command("qmp_capabilities")

    def command(self, operation, **arguments):
        self.process.stdin.write(json.dumps({"execute": operation, "arguments": arguments}) + "\n")
        self.process.stdin.flush()
        while True:
            result = self.messages.get(timeout=10)
            if "error" in result:
                raise RuntimeError(result["error"])
            if "return" in result:
                return result["return"]

    def key(self, keys):
        result=self.command("human-monitor-command", **{"command-line": "sendkey " + keys})
        if result.strip():
            raise RuntimeError(result)
        time.sleep(0.15)

    def capture(self, name):
        time.sleep(0.5)
        self.command("screendump", filename=str(self.output / (name + ".png")), format="png")
        self.width, self.height = struct.unpack(">II", (self.output / (name + ".png")).read_bytes()[16:24])
        return self.width, self.height

    def move(self, x, y):
        self.command("input-send-event", events=[
            {"type": "abs", "data": {"axis": "x", "value": round(x * 32767 / (self.width-1))}},
            {"type": "abs", "data": {"axis": "y", "value": round(y * 32767 / (self.height-1))}}])
        time.sleep(0.08)

    def button(self, down):
        self.command("input-send-event", events=[{"type": "btn", "data": {"button": "left", "down": down}}])
        time.sleep(0.1)

    def click(self, x, y):
        self.move(x, y)
        self.button(True)
        self.button(False)

    def drag(self, start, end):
        self.move(*start)
        self.button(True)
        for i in range(1, 11):
            self.move(start[0] + (end[0]-start[0])*i/10, start[1] + (end[1]-start[1])*i/10)
        self.button(False)

    def launch(self, query):
        self.key("meta_l")
        for char in query:
            self.key(char)
        self.key("ret")

    def type_text(self, text):
        names = {".": "dot", " ": "spc", "(": "shift-9", ")": "shift-0", "'": "apostrophe", "=": "equal"}
        for char in text:
            self.key(names.get(char, char))

    def close(self):
        self.process.terminate()
        try:
            self.process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
        self.stderr.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--output", default="build/gui-preview")
    args = parser.parse_args()
    vm = DesktopVM(args.image, args.output)
    try:
        time.sleep(5)
        vm.capture("desktop")
        vm.key("meta_l")
        vm.capture("start-menu")
        for key in "terminal":
            vm.key(key)
        vm.capture("search")
        vm.key("ret")
        vm.capture("terminal")
        for key in "help":
            vm.key(key)
        vm.key("ret")
        vm.capture("terminal-help")
        vm.key("alt-f4")
        vm.capture("closed")
        vm.key("meta_l-e")
        vm.capture("file-manager")
        vm.drag((190, 89), (210, 109))
        vm.capture("window-moved")
        vm.drag((600, 200), (560, 200))
        vm.capture("window-resized")
        vm.click(505, 103)
        vm.capture("window-maximized")
        vm.click(585, 16)
        vm.capture("window-restored")
        vm.click(469, 103)
        vm.capture("window-minimized")
        vm.click(280, 456)
        vm.capture("taskbar-restored")
        vm.key("meta_l-i")
        vm.capture("settings")
        vm.key("alt-tab")
        vm.capture("alt-tab")
        vm.key("alt-f4")
        vm.key("alt-f4")
        vm.launch("editor")
        vm.key("ctrl-n")
        vm.type_text("gui.txt")
        vm.key("ret")
        vm.type_text("hello fsos")
        vm.key("ctrl-s")
        vm.capture("editor")
        vm.key("ctrl-a")
        vm.key("ctrl-x")
        vm.key("ctrl-z")
        vm.capture("editor-undo")
        vm.key("alt-f4")
        vm.launch("devstudio")
        vm.capture("devstudio")
        vm.key("alt-f4")
        vm.key("ctrl-alt-delete")
        vm.capture("task-manager")
        if (vm.output / "desktop.png").read_bytes() == (vm.output / "start-menu.png").read_bytes():
            raise RuntimeError("Start key did not change the desktop")
        serial = (vm.output / "serial.log").read_bytes()
        if b"FSOS_BOOT_OK" not in serial or b"EXCEPTION" in serial:
            raise RuntimeError("Boot failed or kernel exception; inspect serial.log")
        print("Captured GUI session in", vm.output)
    finally:
        vm.close()


if __name__ == "__main__":
    main()

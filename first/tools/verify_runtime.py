"""Boot a disposable snapshot and require native/Linux user-process completion."""
import argparse
import pathlib
import subprocess
import tempfile
import time

from host_platform import detect

MARKERS = (b"FSOS_BOOT_OK", b"Spawn done!", b"Hello World from ELF!",
           b"Hello from Linux!")


def verify(image, memory=256, timeout=45, log_path=None):
    qemu = detect().tools.get("qemu")
    if not qemu:
        raise RuntimeError("QEMU is required")
    with tempfile.TemporaryDirectory(prefix="fsos-runtime-") as directory:
        log = pathlib.Path(directory) / "serial.log"
        err = pathlib.Path(directory) / "qemu.log"
        command = [qemu, "-drive", "file=%s,format=raw" % pathlib.Path(image).resolve().as_posix(),
                   "-snapshot", "-m", str(memory), "-display", "none", "-monitor", "none",
                   "-serial", "file:" + str(log), "-no-reboot"]
        with err.open("wb") as stderr:
            process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=stderr)
            data = b""
            complete_at = None
            ok = False
            try:
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    time.sleep(0.2)
                    data = log.read_bytes() if log.exists() else b""
                    if process.poll() is not None or b"EXCEPTION" in data:
                        break
                    if all(marker in data for marker in MARKERS):
                        if complete_at is None:
                            complete_at = time.monotonic()
                        if time.monotonic() - complete_at >= 3:
                            ok = True
                            break
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            if log_path:
                pathlib.Path(log_path).write_bytes(data)
            missing = [m.decode() for m in MARKERS if m not in data]
            print("[%s] %dMB runtime; missing markers: %s" %
                  ("PASS" if ok else "FAIL", memory, missing))
            if not ok:
                print(data[-6000:].decode(errors="replace"))
                print(err.read_text(errors="replace"))
            return 0 if ok else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--memory", type=int, default=256)
    parser.add_argument("--timeout", type=int, default=45)
    parser.add_argument("--log")
    args = parser.parse_args()
    raise SystemExit(verify(args.image, args.memory, args.timeout, args.log))

"""Run DevStudio's three sample programs in a disposable 256MB QEMU guest."""
import argparse
import time
from verify_gui import DesktopVM


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--output", default="build/gui-language-preview")
    args = parser.parse_args()
    vm = DesktopVM(args.image, args.output)
    try:
        time.sleep(5)
        vm.launch("devstudio")
        for name in ("smoke.py", "smoke.c", "smoke.java"):
            vm.key("ctrl-n")
            vm.type_text(name)
            vm.key("ret")
            vm.key("ctrl-r")
            time.sleep(1)
            vm.capture(name.replace(".", "-"))
        data = (vm.output / "serial.log").read_bytes()
        for marker in (b"FSOS_BOOT_OK", b"hello from FSOS", b"CINT_OK", b"JVM_OK"):
            if marker not in data:
                raise RuntimeError("Missing sample output: " + marker.decode())
        if b"EXCEPTION" in data:
            raise RuntimeError("Kernel exception during language regression")
        print("[PASS] Python, C subset and Java subset samples; 256MB guest")
    finally:
        vm.close()


if __name__ == "__main__":
    main()

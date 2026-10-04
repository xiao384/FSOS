#!/usr/bin/env python3
"""Prepare an isolated BIOS VMware test disk, or serve the Windows BT bridge."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_platform import detect

PROJECT = Path(__file__).resolve().parents[2]
DEFAULT_IMAGE = PROJECT / "first" / "output" / "image.img"
DEFAULT_OUT = PROJECT / "build" / "connectivity-vmware"
DEFAULT_PIPE = r"\\.\pipe\fsos-bluetooth"
DISK_NAME = "FSOS-connectivity.vmdk"
VMX_NAME = "FSOS-connectivity.vmx"


def validate_pipe_name(name):
    if not re.fullmatch(r"\\\\\.\\pipe\\[A-Za-z0-9_.-]{1,100}", name):
        raise ValueError("Use a local Windows pipe such as " + DEFAULT_PIPE)
    return name


def vmx_text(bluetooth_windows=False, pipe_name=DEFAULT_PIPE):
    """Fixed relative disk/log paths keep the generated directory relocatable."""
    if bluetooth_windows:
        validate_pipe_name(pipe_name)
    config = {
        ".encoding": "UTF-8", "config.version": "8", "virtualHW.version": "10",
        "virtualHW.productCompatibility": "hosted", "displayName": "FSOS Network and Bluetooth",
        "guestOS": "other-64", "firmware": "bios", "memsize": "1024", "numvcpus": "1",
        "floppy0.present": "FALSE", "ide0:0.present": "TRUE", "ide0:0.fileName": DISK_NAME,
        "ide0:0.deviceType": "disk", "ide0:0.mode": "persistent", "ide0:0.startConnected": "TRUE",
        "bios.bootOrder": "hdd", "ethernet0.present": "TRUE", "ethernet0.connectionType": "nat",
        "ethernet0.virtualDev": "e1000", "ethernet0.addressType": "generated",
        "ethernet0.startConnected": "TRUE", "ethernet0.wakeOnPcktRcv": "FALSE",
        "usb.present": "FALSE", "ehci.present": "FALSE", "usb_xhci.present": "FALSE",
        "sound.present": "FALSE", "serial0.present": "TRUE", "serial0.fileType": "file",
        "serial0.fileName": "vmware-serial.log", "serial0.startConnected": "TRUE",
        "serial0.yieldOnMsrRead": "FALSE", "answer.msg.serial.file.open": "Append",
        "serial1.present": "TRUE" if bluetooth_windows else "FALSE",
    }
    if bluetooth_windows:
        config.update({"serial1.fileType": "pipe", "serial1.fileName": pipe_name,
                       "serial1.pipe.endPoint": "client", "serial1.pipe.client.application": "TRUE",
                       "serial1.startConnected": "TRUE", "serial1.yieldOnMsrRead": "FALSE"})
    # VMX uses literal Windows backslashes in paths. Validation excludes quote/newline injection.
    return "\n".join(f'{key} = "{value}"' for key, value in config.items()) + "\n"


def resolve_qemu_img(explicit=None):
    override = explicit or os.environ.get("FSOS_QEMU_IMG")
    if override:
        found = shutil.which(str(override))
        if found:
            return str(Path(found).resolve())
        candidate = Path(override).expanduser()
        if candidate.is_file():
            return str(candidate.resolve())
        raise FileNotFoundError("qemu-img executable not found: " + str(override))
    facts = detect()
    candidates = []
    if facts.tools.get("qemu"):
        candidates.append(str(Path(facts.tools["qemu"]).parent))
    if facts.family == "windows":
        for env in ("ProgramFiles", "ProgramFiles(x86)"):
            if os.environ.get(env):
                candidates.append(str(Path(os.environ[env]) / "qemu"))
    else:
        candidates += ["/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/opt/local/bin"]
    found = facts.resolve_tool(["qemu-img", "qemu-img.exe"], candidates=candidates)
    if not found:
        raise FileNotFoundError("qemu-img not found; pass --qemu-img or set FSOS_QEMU_IMG")
    return found


def _check_targets(out, replace):
    if any(out.glob("*.lck")):
        raise RuntimeError("VMware lock found; shut down the test VM before preparing its disk")
    # Replacing a base disk beneath snapshots would break the snapshot chain.
    if any(out.glob("FSOS-connectivity-*.vmdk")):
        raise RuntimeError("Snapshot/extent disks found; choose a fresh --out directory")
    for name in (DISK_NAME, VMX_NAME):
        path = out / name
        if path.is_symlink() or (path.exists() and not path.is_file()):
            raise FileExistsError("Refusing a linked/non-file target: " + str(path))
        if path.exists() and not replace:
            raise FileExistsError("Target exists; use another --out or explicit --replace: " + str(path))


def _publish(source, target, replace):
    if replace:
        os.replace(source, target)
    elif os.name == "nt":
        # Windows rename fails if the destination appeared after the preflight.
        os.rename(source, target)
    else:
        # Same-volume link publishes atomically without clobbering an existing file.
        os.link(source, target)
        source.unlink()


def prepare(image=DEFAULT_IMAGE, out=DEFAULT_OUT, *, bluetooth_windows=False,
            pipe_name=DEFAULT_PIPE, replace=False, qemu_img=None):
    image = Path(image).expanduser().resolve()
    out = Path(out).expanduser().resolve()
    if not image.is_file():
        raise FileNotFoundError("Raw FSOS boot image not found: " + str(image))
    if image == out / DISK_NAME or image == out / VMX_NAME:
        raise ValueError("Source image must differ from generated targets")
    with image.open("rb") as source:
        boot = source.read(512)
    if len(boot) != 512 or boot[510:] != b"\x55\xaa":
        raise ValueError("Expected a raw FSOS BIOS boot disk with a 55AA boot signature")
    config = vmx_text(bluetooth_windows, pipe_name)
    _check_targets(out, replace)
    tool = resolve_qemu_img(qemu_img)
    out.mkdir(parents=True, exist_ok=True)
    # Staging and its cleanup are confined to this explicitly resolved output directory.
    with tempfile.TemporaryDirectory(prefix=".fsos-convert-", dir=out) as temp:
        stage = Path(temp).resolve()
        if stage.parent != out:
            raise RuntimeError("Staging directory escaped the output directory")
        disk, vmx = stage / DISK_NAME, stage / VMX_NAME
        cmd = [tool, "convert", "-f", "raw", "-O", "vmdk", "-o",
               "subformat=monolithicSparse,adapter_type=ide", str(image), str(disk)]
        result = subprocess.run(cmd, capture_output=True, text=True, shell=False)
        if result.returncode:
            raise RuntimeError("qemu-img convert failed: " + (result.stderr or result.stdout).strip())
        if not disk.is_file() or disk.stat().st_size == 0:
            raise RuntimeError("qemu-img returned success without producing a VMDK")
        vmx.write_text(config, encoding="utf-8")
        _check_targets(out, replace)
        _publish(disk, out / DISK_NAME, replace)
        _publish(vmx, out / VMX_NAME, replace)
    return {"vmx": str(out / VMX_NAME), "vmdk": str(out / DISK_NAME),
            "serial_log": str(out / "vmware-serial.log"), "network": "VMware e1000 / NAT",
            "bluetooth": "Windows host bridge / COM2" if bluetooth_windows else "disabled",
            "pipe": pipe_name if bluetooth_windows else None}


def parser():
    root = argparse.ArgumentParser(description=__doc__)
    commands = root.add_subparsers(dest="command", required=True)
    build = commands.add_parser("prepare", help="Convert a raw image and create a BIOS VMware VMX")
    build.add_argument("--image", type=Path, default=DEFAULT_IMAGE)
    build.add_argument("--out", type=Path, default=DEFAULT_OUT)
    build.add_argument("--bluetooth-windows", action="store_true", help="Connect COM2 to an optional Windows host bridge")
    build.add_argument("--pipe", default=DEFAULT_PIPE)
    build.add_argument("--replace", action="store_true", help="Replace this test VM disk/config; discards its saved guest changes")
    build.add_argument("--qemu-img", help="Path to qemu-img, including paths with spaces")
    serve = commands.add_parser("serve-bluetooth", help="Serve a Windows classic Bluetooth bridge for VMware COM2")
    serve.add_argument("--pipe", default=DEFAULT_PIPE)
    return root


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        if args.command == "serve-bluetooth":
            validate_pipe_name(args.pipe)
            from windows_bluetooth import main as bluetooth_main
            return bluetooth_main(["serve", "--pipe", args.pipe])
        result = prepare(args.image, args.out, bluetooth_windows=args.bluetooth_windows,
                         pipe_name=args.pipe, replace=args.replace, qemu_img=args.qemu_img)
        print(json.dumps(result, ensure_ascii=False, indent=2))
        return 0
    except (OSError, ValueError, RuntimeError) as exc:
        print("[connectivity] " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

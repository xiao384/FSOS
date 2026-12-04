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
from vmware_display_check import check as _check_display, parse_target

PROJECT = Path(__file__).resolve().parents[2]
DEFAULT_IMAGE = PROJECT / "first" / "output" / "image.img"
DEFAULT_OUT = PROJECT / "build" / "connectivity-vmware"
DEFAULT_PIPE = r"\\.\pipe\fsos-bluetooth"
DISK_NAME = "FSOS-connectivity.vmdk"
VMX_NAME = "FSOS-connectivity.vmx"
UEFI_VMDK = PROJECT / "first" / "output" / "Auto" / "FSOS_UEFI.vmdk"
UEFI_DISK_IMG = PROJECT / "first" / "output" / "uefi_disk.img"
ARTIFACT_DIR = PROJECT / "first" / "output"


class MissingUefiSource(FileNotFoundError):
    """UEFI 产物缺失且未允许自动打包 (退出码 4)。"""


class AutoPackFailed(RuntimeError):
    """自动打包失败 (退出码 1)。"""


class DisplayCheckFailed(RuntimeError):
    """打包自检未通过 (退出码 1, 产物保留供排障)。"""


def _normalize_firmware(firmware):
    value = str(firmware).strip().lower()
    if value in ("uefi", "efi"):
        return "uefi"
    if value == "bios":
        return "bios"
    raise ValueError("firmware must be uefi or bios")


def _auto_pack():
    """执行 UEFI 端到端打包, 失败时明确报错 (不静默降级 BIOS)。"""
    fsos = Path(__file__).resolve().parent / "fsos.py"
    cp = subprocess.run([sys.executable, str(fsos), "pack", "--uefi", "--vmdk"],
                        capture_output=True, text=True)
    if cp.returncode != 0:
        raise AutoPackFailed("auto pack failed: " + (cp.stderr or cp.stdout).strip())


def _resolve_uefi_source(auto_pack=True):
    """优先复用已打包 VMDK, 其次转换 uefi_disk.img, 最后自动打包。"""
    if UEFI_VMDK.is_file():
        return UEFI_VMDK, "vmdk"
    if UEFI_DISK_IMG.is_file():
        return UEFI_DISK_IMG, "raw"
    if not auto_pack:
        raise MissingUefiSource(
            "UEFI source missing; run `python first/tools/fsos.py pack --uefi --vmdk` "
            "or drop --no-auto-pack")
    _auto_pack()
    if UEFI_VMDK.is_file():
        return UEFI_VMDK, "vmdk"
    if UEFI_DISK_IMG.is_file():
        return UEFI_DISK_IMG, "raw"
    raise AutoPackFailed("pack finished without producing a UEFI artifact")


def _run_display_check(vmx_path, firmware, target, artifact_dir):

    width, height = parse_target(target)
    report = _check_display(vmx_path, firmware=firmware, target=(width, height),
                            artifact_dir=artifact_dir)
    if report["verdict"] != "PASS":
        details = "; ".join(part["id"] + ":" + part["detail"]
                            for part in report["checks"] if not part["ok"])
        raise DisplayCheckFailed(details or "display self-check failed")
    return report


def _print_summary(firmware, target, report):
    width, height = target if isinstance(target, tuple) else (0, 0)
    display = "GOP" if firmware == "uefi" else "VBE"
    highest = ("firmware max (target 1920x1080)" if firmware == "uefi"
               else "VBE mode list (not guaranteed 1920x1080)")
    print(f"[connectivity] firmware={'efi' if firmware == 'uefi' else 'bios'} "
          f"display={display} target={width}x{height} "
          f"vram={report['vram']} highest={highest} check={report['verdict']}")


def validate_pipe_name(name):
    if not re.fullmatch(r"\\\\\.\\pipe\\[A-Za-z0-9_.-]{1,100}", name):
        raise ValueError("Use a local Windows pipe such as " + DEFAULT_PIPE)
    return name


def vmx_text(bluetooth_windows=False, pipe_name=DEFAULT_PIPE, firmware="bios"):
    """Fixed relative disk/log paths keep the generated directory relocatable."""
    if bluetooth_windows:
        validate_pipe_name(pipe_name)
    firmware = str(firmware).strip().lower()
    if firmware == "uefi":
        firmware = "efi"
    if firmware not in ("efi", "bios"):
        raise ValueError("firmware must be uefi or bios")
    config = {
        ".encoding": "UTF-8", "config.version": "8", "virtualHW.version": "10",
        "virtualHW.productCompatibility": "hosted",
        "displayName": ("FSOS Network and Bluetooth (%s 1920x1080)"
                        % ("UEFI" if firmware == "efi" else "BIOS")),
        "guestOS": "other-64", "firmware": firmware, "memsize": "1024", "numvcpus": "1",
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
        "svga.vramSize": "33554432", "svga.maxWidth": "1920",
        "svga.maxHeight": "1080", "svga.autodetect": "FALSE",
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
    # A suspended VM may have released its lock but still retains memory/device
    # state tied to the old disk. Do not replace the disk below that state.
    if any(out.glob("*.vmss")) or any(out.glob("*.vmsn")):
        raise RuntimeError("Suspended/snapshot VM state found; choose a fresh --out directory")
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
            pipe_name=DEFAULT_PIPE, replace=False, qemu_img=None,
            firmware="uefi", target=(1920, 1080), auto_pack=True,
            artifact_dir=None, run_check=True):
    firmware = _normalize_firmware(firmware)
    target = parse_target(target)
    image = Path(image).expanduser().resolve()
    out = Path(out).expanduser().resolve()
    artifact_dir = (Path(artifact_dir).expanduser().resolve()
                    if artifact_dir else ARTIFACT_DIR)
    _check_targets(out, replace)

    if firmware == "bios":
        if not image.is_file():
            raise FileNotFoundError("Raw FSOS boot image not found: " + str(image))
        if image == out / DISK_NAME or image == out / VMX_NAME:
            raise ValueError("Source image must differ from generated targets")
        with image.open("rb") as source:
            boot = source.read(512)
        if len(boot) != 512 or boot[510:] != b"\x55\xaa":
            raise ValueError("Expected a raw FSOS BIOS boot disk with a 55AA boot signature")
        source, source_kind = image, "raw"
    else:
        source, source_kind = _resolve_uefi_source(auto_pack)
        if source == out / DISK_NAME or source == out / VMX_NAME:
            raise ValueError("Source image must differ from generated targets")

    config = vmx_text(bluetooth_windows, pipe_name, firmware)
    _check_targets(out, replace)
    tool = resolve_qemu_img(qemu_img) if source_kind == "raw" else None
    out.mkdir(parents=True, exist_ok=True)
    # Staging and its cleanup are confined to this explicitly resolved output directory.
    with tempfile.TemporaryDirectory(prefix=".fsos-convert-", dir=out) as temp:
        stage = Path(temp).resolve()
        if stage.parent != out:
            raise RuntimeError("Staging directory escaped the output directory")
        disk, vmx = stage / DISK_NAME, stage / VMX_NAME
        if source_kind == "vmdk":
            shutil.copyfile(source, disk)
        else:
            cmd = [tool, "convert", "-f", "raw", "-O", "vmdk", "-o",
                   "subformat=monolithicSparse,adapter_type=ide", str(source), str(disk)]
            result = subprocess.run(cmd, capture_output=True, text=True, shell=False)
            if result.returncode:
                raise RuntimeError("qemu-img convert failed: " + (result.stderr or result.stdout).strip())
            if not disk.is_file() or disk.stat().st_size == 0:
                raise RuntimeError("qemu-img returned success without producing a VMDK")
        vmx.write_text(config, encoding="utf-8")
        _check_targets(out, replace)
        _publish(disk, out / DISK_NAME, replace)
        _publish(vmx, out / VMX_NAME, replace)

    report = None
    if run_check:
        report = _run_display_check(out / VMX_NAME, firmware, target, artifact_dir)
        _print_summary(firmware, target, report)
    return {"vmx": str(out / VMX_NAME), "vmdk": str(out / DISK_NAME),
            "serial_log": str(out / "vmware-serial.log"), "network": "VMware e1000 / NAT",
            "bluetooth": "Windows host bridge / COM2" if bluetooth_windows else "disabled",
            "pipe": pipe_name if bluetooth_windows else None,
            "firmware": "efi" if firmware == "uefi" else "bios",
            "display_path": "GOP" if firmware == "uefi" else "VBE",
            "target": "%dx%d" % tuple(target), "vram": report["vram"] if report else None,
            "check_report": report}


def parser():
    root = argparse.ArgumentParser(description=__doc__)
    commands = root.add_subparsers(dest="command", required=True)
    build = commands.add_parser(
        "prepare",
        help="Create a VMware package (default: UEFI/GOP, target 1920x1080; "
             "bios: VBE, max resolution depends on the mode list)")
    build.add_argument("--image", type=Path, default=DEFAULT_IMAGE,
                       help="BIOS raw image source (--firmware bios only)")
    build.add_argument("--out", type=Path, default=DEFAULT_OUT)
    build.add_argument("--firmware", choices=("uefi", "bios"), default="uefi",
                       help="uefi: GOP path, 1920x1080 target; bios: VBE path, "
                            "not guaranteed to reach 1920x1080")
    build.add_argument("--target-resolution", default="1920x1080",
                       help="Target WxH recorded in the VMX and used by the display self-check")
    build.add_argument("--no-auto-pack", action="store_true",
                       help="Fail (exit 4) instead of running pack --uefi when UEFI artifacts are missing")
    build.add_argument("--artifact-dir", type=Path,
                       help="Directory holding uefi_disk.img / image.img for the display self-check")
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
                         pipe_name=args.pipe, replace=args.replace, qemu_img=args.qemu_img,
                         firmware=args.firmware, target=args.target_resolution,
                         auto_pack=not args.no_auto_pack, artifact_dir=args.artifact_dir)
        print(json.dumps(result, ensure_ascii=False, indent=2))
        return 0
    except MissingUefiSource as exc:
        print("[connectivity] " + str(exc), file=sys.stderr)
        return 4
    except DisplayCheckFailed as exc:
        print("[connectivity] display self-check failed: " + str(exc), file=sys.stderr)
        return 1
    except (OSError, ValueError, RuntimeError) as exc:
        print("[connectivity] " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

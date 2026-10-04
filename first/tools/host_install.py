"""Per-user portable FSOS installation. No admin rights or registry changes.

Updates stage a new disk, preserve the complete user-data interval and switch
an atomic manifest only after fsync. The preceding release remains available
for rollback. Run/install/update/uninstall share an exclusive directory lock.
Rollback restores the previous disk INCLUDING its older guest user data.
"""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import uuid

MANIFEST = "fsos-install.json"
LAUNCHER = "fsos_host.py"
CHUNK = 4 * 1024 * 1024


def default_prefix(family=None, env=None, home=None):
    family = family or platform.system()
    env = os.environ if env is None else env
    home = Path.home() if home is None else Path(home)
    if family == "Windows":
        return Path(env.get("LOCALAPPDATA", home / "AppData/Local")) / "FSOS"
    if family == "Darwin":
        return home / "Library/Application Support/FSOS"
    return Path(env.get("XDG_DATA_HOME", home / ".local/share")) / "fsos"


def safe_root(prefix):
    root = Path(prefix).expanduser().absolute()
    for path in (root, *root.parents):
        if path.is_symlink() or (hasattr(path, "is_junction") and path.is_junction()):
            raise ValueError("Installation path must not traverse a symlink/junction")
    if root == Path(root.anchor):
        raise ValueError("A filesystem root cannot be an installation directory")
    return root


def owned(root, name):
    path = root / name
    if path.is_symlink() or (hasattr(path, "is_junction") and path.is_junction()):
        raise ValueError("Refusing redirected managed file: " + str(path))
    return path


@contextmanager
def locked(root):
    root.mkdir(parents=True, exist_ok=True, mode=0o700)
    path = owned(root, ".fsos-lock")
    try:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    except FileExistsError as exc:
        raise RuntimeError("FSOS is running or another operation holds .fsos-lock") from exc
    try:
        with os.fdopen(fd, "w") as stream:
            stream.write(str(os.getpid()))
        yield
    finally:
        path.unlink()


def read_manifest(root):
    data = json.loads(owned(root, MANIFEST).read_text(encoding="utf-8"))
    if data.get("format") != 1:
        raise ValueError("Unsupported installation format")
    for key in ("current", "previous"):
        value = data.get(key)
        if value is not None and not re.fullmatch(r"disk-[0-9a-f]{32}\.img", value):
            raise ValueError("Invalid managed disk name")
    if not data.get("current"):
        raise ValueError("Missing active disk")
    validate_layout(data["layout"])
    return data


def validate_layout(layout):
    fields = ("DISK_SECTORS", "LBA_USER_SB", "LBA_MOD_CINT", "LBA_MOD_JVM", "MOD_REGION_SECTORS")
    if any(type(layout.get(k)) is not int or layout[k] <= 0 for k in fields):
        raise ValueError("Invalid disk layout")
    if not (layout["LBA_USER_SB"] < layout["LBA_MOD_CINT"] and
            layout["LBA_MOD_CINT"] + layout["MOD_REGION_SECTORS"] <= layout["LBA_MOD_JVM"] and
            layout["LBA_MOD_JVM"] + layout["MOD_REGION_SECTORS"] <= layout["DISK_SECTORS"]):
        raise ValueError("Overlapping disk regions")


def layout_from(path):
    text = Path(path).read_text(encoding="utf-8")
    layout = {name: int(value) for name, value in re.findall(r"^\s*#define\s+(\w+)\s+(\d+)", text, re.M)}
    validate_layout(layout)
    return layout


def copy_range(source, dest, start, end):
    source.seek(start)
    dest.seek(start)
    while start < end:
        data = source.read(min(CHUNK, end - start))
        if not data:
            raise ValueError("Truncated source disk")
        if data.count(0) == len(data):
            dest.seek(len(data), os.SEEK_CUR)
        else:
            dest.write(data)
        start += len(data)


def stage_disk(source, target, layout, user_disk=None):
    size = layout["DISK_SECTORS"] * 512
    if Path(source).stat().st_size != size or (user_disk and Path(user_disk).stat().st_size != size):
        raise ValueError("Disk size differs from layout; explicit migration is required")
    with open(source, "rb") as incoming, open(target, "xb") as dest:
        incoming.seek(510)
        if incoming.read(2) != b"\x55\xaa":
            raise ValueError("Not a supported BIOS disk image")
        first = layout["LBA_USER_SB"] * 512
        last = layout["LBA_MOD_CINT"] * 512
        copy_range(incoming, dest, 0, first)
        if user_disk:
            with open(user_disk, "rb") as user:
                copy_range(user, dest, first, last)
        else:
            copy_range(incoming, dest, first, last)
        copy_range(incoming, dest, last, size)
        dest.truncate(size)
        dest.flush()
        os.fsync(dest.fileno())
    target.chmod(0o600)


def atomic_json(root, name, data):
    temp = owned(root, name + ".new")
    with temp.open("x", encoding="utf-8") as stream:
        json.dump(data, stream, indent=2)
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(temp, owned(root, name))


def install(prefix, image, layout, update=False):
    root = safe_root(prefix)
    validate_layout(layout)
    with locked(root):
        exists = owned(root, MANIFEST).exists()
        if exists != update:
            raise ValueError("Use update for an existing installation; install for a new one")
        old = read_manifest(root) if exists else None
        if old and old["layout"] != layout:
            raise ValueError("Layout changed; update requires a separate data migration")
        if not old and any(p.name not in (".fsos-lock", "user-data.img", "user-data.json") for p in root.iterdir()):
            raise ValueError("New installation requires an empty directory or retained FSOS data")
        user_disk = owned(root, old["current"]) if old else owned(root, "user-data.img")
        if old and not user_disk.is_file():
            raise ValueError("Active user disk is missing; refusing to reset user data")
        if not old and user_disk.exists():
            retained = json.loads(owned(root, "user-data.json").read_text(encoding="utf-8"))
            if retained != layout:
                raise ValueError("Retained user data uses a different disk layout")
        name = "disk-" + uuid.uuid4().hex + ".img"
        target = owned(root, name)
        committed = False
        try:
            stage_disk(image, target, layout, user_disk if user_disk.exists() else None)
            # Refresh the standalone launcher before committing the image pointer.
            launcher = owned(root, LAUNCHER)
            temp_launcher = owned(root, LAUNCHER + ".new")
            with temp_launcher.open("xb") as stream:
                stream.write(Path(__file__).read_bytes())
            os.replace(temp_launcher, launcher)
            atomic_json(root, MANIFEST, dict(format=1, current=name,
                        previous=old["current"] if old else None, layout=layout))
            committed = True
        finally:
            if not committed and target.exists():
                target.unlink()
            if not committed and not old:
                owned(root, LAUNCHER).unlink(missing_ok=True)
            for temp in (MANIFEST + ".new", LAUNCHER + ".new"):
                owned(root, temp).unlink(missing_ok=True)
        # Keep exactly one preceding release; cleanup cannot invalidate the commit.
        if old and old.get("previous"):
            owned(root, old["previous"]).unlink(missing_ok=True)
        if not old and user_disk.exists():
            user_disk.unlink()
            owned(root, "user-data.json").unlink(missing_ok=True)
    return root


def rollback(prefix):
    root = safe_root(prefix)
    with locked(root):
        data = read_manifest(root)
        if not data.get("previous") or not owned(root, data["previous"]).is_file():
            raise ValueError("No previous release")
        # Rollback also rolls back guest data to the snapshot from that update.
        data["current"], data["previous"] = data["previous"], data["current"]
        atomic_json(root, MANIFEST, data)


def uninstall(prefix, purge=False):
    root = safe_root(prefix)
    with locked(root):
        data = read_manifest(root)
        active = owned(root, data["current"])
        retained = owned(root, "user-data.img")
        if not purge:
            if retained.exists():
                raise ValueError("Existing user-data.img must be moved aside before uninstall")
            atomic_json(root, "user-data.json", data["layout"])
            os.replace(active, retained)
        for name in (data["current"], data.get("previous"), LAUNCHER, MANIFEST):
            if name:
                owned(root, name).unlink(missing_ok=True)
        if purge:
            retained.unlink(missing_ok=True)
            owned(root, "user-data.json").unlink(missing_ok=True)
    # Unknown files are never removed.
    try:
        root.rmdir()
    except OSError:
        pass


def run(prefix, memory=256, snapshot=False, qemu=None):
    root = safe_root(prefix)
    with locked(root):
        data = read_manifest(root)
        executable = qemu or os.environ.get("FSOS_QEMU") or shutil.which("qemu-system-x86_64")
        if not executable and platform.system() == "Windows":
            candidate = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "qemu/qemu-system-x86_64.exe"
            if candidate.is_file():
                executable = str(candidate)
        if not executable:
            raise ValueError("Install QEMU or set FSOS_QEMU to its executable path")
        disk = str(owned(root, data["current"])).replace(",", ",,")
        command = [executable, "-m", str(memory), "-drive", "file=" + disk + ",format=raw", "-no-reboot"]
        if snapshot:
            command.append("-snapshot")
        return subprocess.call(command)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("install", "update", "run", "status", "rollback", "uninstall"))
    installed = Path(__file__).name == LAUNCHER
    parser.add_argument("--prefix", type=Path, default=Path(__file__).parent if installed else default_prefix())
    parser.add_argument("--image", type=Path)
    parser.add_argument("--layout", type=Path, default=Path(__file__).resolve().parents[1] / "layout.h")
    parser.add_argument("--purge-user-data", action="store_true")
    parser.add_argument("--snapshot", action="store_true")
    parser.add_argument("--memory", type=int, default=256)
    args = parser.parse_args()
    try:
        if args.action in ("install", "update"):
            if not args.image:
                parser.error("--image is required")
            install(args.prefix, args.image, layout_from(args.layout), args.action == "update")
        elif args.action == "run":
            if args.memory < 256:
                parser.error("--memory must be at least 256 MB")
            return run(args.prefix, args.memory, args.snapshot)
        elif args.action == "uninstall":
            uninstall(args.prefix, args.purge_user_data)
        elif args.action == "rollback":
            rollback(args.prefix)
        else:
            print(json.dumps(read_manifest(safe_root(args.prefix)), indent=2))
        print("FSOS", args.action, "OK:", args.prefix)
        return 0
    except (OSError, ValueError, RuntimeError) as error:
        print("FSOS:", error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())

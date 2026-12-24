"""Local UEFI machines. Only generated IDs select writable disks."""
from contextlib import contextmanager
import ctypes
import json
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import tempfile
import uuid


LIBRARY_ROOT = Path(os.environ.get("LOCALAPPDATA") or Path.home() / "AppData/Local") / "XSX Workstation/Machines"
IMAGE_TOOL = Path(__file__).resolve().parents[1] / "build/qemu/qemu-img.exe"
PROFILE = re.compile(r"ws-[0-9a-f]{32}")
FIELDS = {"id", "name", "cpus", "memory_mb", "disk_gb", "iso", "removed"}
LIMITS = {"cpus": (1, 64), "memory_mb": (512, 262144), "disk_gb": (1, 16384)}


def _local(path):
    if not path.is_absolute() or ".." in path.parts or str(path).startswith(("//", "\\\\")):
        raise ValueError("Choose a local absolute path.")
    if os.name == "nt":
        if (not re.fullmatch("[A-Za-z]:", path.drive) or ":" in str(path)[2:]
                or ctypes.windll.kernel32.GetDriveTypeW(path.anchor) not in (2, 3, 5, 6)):
            raise ValueError("Choose a local drive.")
    # Check ancestors first so a junction cannot silently redirect an operation.
    for part in (*reversed(path.parents), path):
        try:
            info = part.lstat()
        except FileNotFoundError:
            break
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f"Linked paths are unsupported: {part}")
    return path


def _folder(profile):
    if not isinstance(profile, str) or not PROFILE.fullmatch(profile):
        raise ValueError("Unknown VM identifier.")
    return _local(LIBRARY_ROOT / profile)


def _regular(path, *, managed=False):
    info = _local(path).stat()
    if not stat.S_ISREG(info.st_mode) or not info.st_size or (managed and info.st_nlink != 1):
        raise ValueError(f"Expected a nonempty regular file: {path}")
    return info


def _media(value, *, required):
    if not isinstance(value, (str, Path)) or Path(value).suffix.lower() != ".iso":
        raise ValueError("Select a local installer ISO.")
    path = Path(value)
    if not path.is_absolute() or ".." in path.parts or "\0" in str(path):
        raise ValueError("Select an absolute ISO path.")
    if required:
        _regular(path)
    return path


def _machine(record, profile, *, removed=False, boot=False):
    folder = _folder(profile)
    if (not isinstance(record, dict) or set(record) not in (FIELDS, FIELDS | {"disk_bytes"}) or record["id"] != profile
            or type(record["removed"]) is not bool or (removed is not None and record["removed"] != removed)):
        raise ValueError("Invalid VM registration or unexpected removal state.")
    name = record["name"]
    if (not isinstance(name, str) or not 1 <= len(name) <= 64 or name.strip() != name
            or not name.isprintable() or name in (".", "..") or any(c in name for c in '/\\:*?"<>|')):
        raise ValueError("Use a VM name of 1–64 printable characters without filename punctuation.")
    for key, (low, high) in LIMITS.items():
        if type(record[key]) is not int or not low <= record[key] <= high:
            raise ValueError(f"{key} must be an integer from {low} through {high}.")
    if "disk_bytes" in record:
        size = record["disk_bytes"]
        if (type(size) is not int or size <= 0 or size % 512
                or (size + (1 << 30) - 1) >> 30 != record["disk_gb"]):
            raise ValueError("Invalid imported disk capacity.")
    machine = dict(record)
    del machine["removed"]
    machine["disk"] = folder / "disk.qcow2"
    if record["iso"] is not None:
        machine["iso"] = _media(record["iso"], required=boot)
    return machine


def _check_disk(machine):
    # These are standalone qcow2 images. Reject external data or backing files
    # before giving an emulator a writable handle.
    disk = machine["disk"]
    _regular(disk, managed=True)
    with disk.open("rb") as stream:
        header = stream.read(104)
    if len(header) != 104:
        raise ValueError("Truncated VM disk.")
    magic, version, offset, length, _, size = struct.unpack_from(">4sIQIIQ", header)
    if (magic != b"QFI\xfb" or version != 3 or offset or length
            or size != machine.get("disk_bytes", machine["disk_gb"] << 30)
            or struct.unpack_from(">Q", header, 72)[0] & 4):
        raise ValueError("Expected a standalone qcow2 disk matching this VM.")


def _unique_keys(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("Duplicate field in VM registration.")
    return result


def _read(profile, *, removed=False, boot=False):
    path = _folder(profile) / "machine.json"
    if _regular(path, managed=True).st_size > 65536:
        raise ValueError("Oversized VM registration.")
    try:
        record = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=_unique_keys)
    except RecursionError as exc:
        raise ValueError("Malformed VM registration.") from exc
    machine = _machine(record, profile, removed=removed, boot=boot)
    if boot:
        _check_disk(machine)
    return machine


def _list(removed):
    machines = []
    if _local(LIBRARY_ROOT).is_dir():
        for folder in LIBRARY_ROOT.iterdir():
            if PROFILE.fullmatch(folder.name):
                try:
                    machines.append(_read(folder.name, removed=removed))
                except (OSError, ValueError):
                    # A missing or broken registration cannot be launched.
                    continue
    return sorted(machines, key=lambda m: (m["name"].casefold(), m["id"]))


def list_machines():
    return _list(False)


def list_removed():
    return _list(True)


def load_machine(profile):
    return _read(profile, boot=True)


def _unique_name(name):
    if any(vm["name"].casefold() == name.casefold() for vm in list_machines()):
        raise ValueError("A VM with this name is already registered.")


def _save(machine, *, removed=False):
    folder = _folder(machine["id"])
    record = dict(machine, removed=removed)
    del record["disk"]
    if record["iso"] is not None:
        record["iso"] = str(record["iso"])
    raw = json.dumps(record, ensure_ascii=False, indent=2) + "\n"
    with tempfile.NamedTemporaryFile(dir=folder, delete=False, mode="w", encoding="utf-8") as stream:
        temp = Path(stream.name)
        try:
            stream.write(raw)
            stream.close()
            temp.replace(folder / "machine.json")
        finally:
            temp.unlink(missing_ok=True)


def _qcow_capacity(file, length):
    # Check before invoking qemu-img, so no backing store or external data
    # reference can be followed when opening the image.
    header = file.read(104)
    if len(header) != 104:
        raise ValueError("Truncated QCOW2 header.")
    magic, version, offset, count, shift, size, crypt = struct.unpack_from(">4sIQIIQI", header)
    if (magic != b"QFI\xfb" or version not in (2, 3) or offset or count or crypt
            or not 9 <= shift <= 21 or length < 1 << shift):
        raise ValueError("Expected a standalone, unencrypted QCOW2 image.")
    if version == 3:
        features = struct.unpack_from(">Q", header, 72)[0]
        header_length = struct.unpack_from(">I", header, 100)[0]
        if features & ~0x18 or not 104 <= header_length <= 1 << shift:
            raise ValueError("Unsupported QCOW2 features or external data.")
    return size


def _vhd_capacity(file, length):
    def checksum(data, pos):
        value = struct.unpack_from(">I", data, pos)[0]
        return value == 0xffffffff - sum(data[:pos]) - sum(data[pos + 4:])

    if length < 1024:
        raise ValueError("Truncated VHD.")
    file.seek(-512, os.SEEK_END)
    footer = file.read(512)
    if (len(footer) != 512 or footer[:8] != b"conectix" or not checksum(footer, 64)
            or struct.unpack_from(">I", footer, 12)[0] != 0x10000):
        raise ValueError("Invalid VHD footer.")
    offset = struct.unpack_from(">Q", footer, 16)[0]
    size, kind = struct.unpack_from(">Q4xI", footer, 48)
    file.seek(0)
    if kind == 2 and offset == 0xffffffffffffffff and length == size + 512:
        if file.read(8) != b"conectix":
            return size
    elif kind == 3 and offset == 512 and file.read(512) == footer:
        header = file.read(1024)
        # Reject differencing images, including any parent ID, name or locator.
        if (len(header) == 1024 and header[:8] == b"cxsparse" and checksum(header, 36)
                and header[8:16] == b"\xff" * 8 and not any(header[40:768])):
            return size
    raise ValueError("Only standalone fixed or dynamic VHD files are supported.")


def _inspect_image(path):
    kind = {".qcow2": "qcow2", ".vhd": "vpc"}.get(path.suffix.casefold())
    if kind is None:
        raise ValueError("Choose a standalone QCOW2 or VHD disk.")
    info = _regular(path)
    with path.open("rb") as file:
        probe = _qcow_capacity if kind == "qcow2" else _vhd_capacity
        size = probe(file, info.st_size)
    if size % 512 or not 0 < size <= LIMITS["disk_gb"][1] << 30:
        raise ValueError("Unsupported virtual disk capacity.")
    return kind, size


def detect_images(folder):
    """Inspect disk headers at the selected level only. Never launch an emulator."""
    found = []
    for path in _local(Path(folder)).iterdir():
        if path.suffix.casefold() in (".qcow2", ".vhd"):
            try:
                _inspect_image(path)
            except (OSError, ValueError):
                continue
            found.append(path)
    return sorted(found, key=lambda path: path.name.casefold())


@contextmanager
def _stable_source(path):
    # Deny writes and replacement while qemu-img reads the validated source.
    # Neither opening this handle nor importing changes the original file.
    _regular(path)
    if os.name != "nt":
        yield
        return
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    open_file = kernel.CreateFileW
    open_file.argtypes = (wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                          wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE)
    open_file.restype = wintypes.HANDLE
    handle = open_file(str(path), 0x80000000, 1, None, 3, 0, None)  # read, share read, open existing
    if handle == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        yield
    finally:
        kernel.CloseHandle(wintypes.HANDLE(handle))


def import_machine(name, disk_path, cpus=8, memory_mb=16384, *, dry_run=False):
    """Import the current guest disk content into a new independent UEFI VM."""
    source = Path(disk_path)
    with _stable_source(source):
        kind, size = _inspect_image(source)
        capacity = (size + (1 << 30) - 1) >> 30
        options = ["convert", "-q", "-f", kind, "-O", "qcow2", str(source), "disk.qcow2"]
        return _provision(name, None, cpus, memory_mb, capacity, options, dry_run, disk_bytes=size)


def create_machine(name, iso, cpus=8, memory_mb=16384, disk_gb=128, *, dry_run=False):
    """Validate the plan first. A dry run creates no directories or image."""
    options = ["create", "-q", "-f", "qcow2", "disk.qcow2", f"{disk_gb}G"]
    return _provision(name, _media(iso, required=True), cpus, memory_mb, disk_gb, options, dry_run)


def _provision(name, iso, cpus, memory_mb, disk_gb, options, dry_run, *, disk_bytes=None):
    profile = "ws-" + uuid.uuid4().hex
    record = dict(id=profile, name=name.strip() if isinstance(name, str) else name, removed=False,
                  cpus=cpus, memory_mb=memory_mb, disk_gb=disk_gb, iso=iso)
    if disk_bytes is not None:
        record["disk_bytes"] = disk_bytes
    machine = _machine(record, profile)
    _unique_name(machine["name"])
    folder = machine["disk"].parent
    if folder.exists():
        raise FileExistsError(f"VM directory already exists: {folder}")
    if dry_run:
        return machine
    if not IMAGE_TOOL.is_file():
        raise FileNotFoundError(f"Missing disk utility: {IMAGE_TOOL}")

    # mkdir must succeed exclusively before qemu-img, which would overwrite a
    # file if pointed at an existing installation. Never use VM names as paths.
    folder.mkdir(parents=True, exist_ok=False)
    try:
        result = subprocess.run([str(IMAGE_TOOL), *options],
                                cwd=folder, stdin=subprocess.DEVNULL, capture_output=True,
                                timeout=7200 if disk_bytes else 30,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if result.returncode:
            raise OSError(f"Disk creation failed. {result.stderr.decode(errors='replace')[:400]}")
        _check_disk(machine)
        _save(machine)
    except Exception as exc:
        machine["disk"].unlink(missing_ok=True)
        folder.rmdir()
        if isinstance(exc, subprocess.TimeoutExpired):
            raise OSError("Disk creation timed out.") from exc
        raise
    return machine


def set_iso(profile, iso_or_None, *, dry_run=False):
    machine = _read(profile)
    machine["iso"] = None if iso_or_None is None else _media(iso_or_None, required=True)
    if not dry_run:
        _save(machine)
    return machine


def remove_machine(profile, *, dry_run=False):
    """Unregister without deleting the VM disk, firmware state, or ISO."""
    machine = _read(profile)
    if not dry_run:
        _save(machine, removed=True)
    return machine


def restore_machine(profile, *, dry_run=False):
    machine = _read(profile, removed=True)
    _unique_name(machine["name"])
    _check_disk(machine)
    if not dry_run:
        _save(machine)
    return machine


def _deletion_plan(profile):
    machine = _read(profile, removed=None)
    folder = _folder(profile)
    allowed = {"machine.json", "disk.qcow2", "uefi-vars.fd", "power.lock"}
    for entry in folder.iterdir():
        if entry.name not in allowed:
            raise ValueError(f"Unexpected VM file. Keep or move {entry.name} before deleting this machine.")
        info = _local(entry).stat()
        if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
            raise ValueError("Delete only standalone, regular VM files.")
        if entry.name == "power.lock" and info.st_size:
            raise ValueError("Unexpected VM power lock contents.")
    _check_disk(machine)
    return machine


def delete_machine(profile, *, dry_run=False):
    """Permanently delete one stopped managed VM. Never traverse or delete ISO media."""
    machine = _deletion_plan(profile)
    folder = _folder(profile)
    lock = folder / "power.lock"
    existing = lock.exists()
    if dry_run and not existing:
        return machine

    # Match the backend's exclusive first-byte lock, even for zero-byte files.
    # Creating the lock exclusively also blocks a concurrent first boot.
    with lock.open("r+b" if existing else "x+b") as handle:
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.lockf(handle, fcntl.LOCK_EX | fcntl.LOCK_NB, 1)
        except OSError as exc:
            raise OSError("Power off the VM in all Workstation windows before deleting it.") from exc
        # Check again after claiming the machine. No recursive deletion.
        if _deletion_plan(profile) != machine:
            raise ValueError("VM registration changed during the operation.")
        if dry_run:
            return machine
        machine["disk"].unlink()
        (folder / "uefi-vars.fd").unlink(missing_ok=True)
        (folder / "machine.json").unlink()
    lock.unlink()
    folder.rmdir()
    return machine

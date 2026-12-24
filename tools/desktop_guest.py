"""Display the built-in snapshots and persistent user-created UEFI machines."""
import argparse
from contextlib import ExitStack, contextmanager
import json
import os
from pathlib import Path
import queue
import re
import stat
from string import ascii_lowercase, digits
import subprocess
import sys
import tempfile
import threading
import time

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from tools.vm_guest import BUILD, KEYS, send


PROFILES = ("ubuntu", "windows")
CUSTOM = re.compile(r"ws-[0-9a-f]{32}")
QKEYS = KEYS | set(ascii_lowercase + digits) | {f"f{i}" for i in range(1, 13)} | {"backspace", "delete"}
CLICK = re.compile(r"click (left|right) ([0-9]{1,5}) ([0-9]{1,5})")


def _parse_input(command):
    if not isinstance(command, str) or len(command) > len("click right 32767 32767"):
        return None
    if command.startswith("key ") and command[4:] in QKEYS:
        return "key", command[4:]
    match = CLICK.fullmatch(command)
    if match:
        button, x, y = match.groups()
        x, y = int(x), int(y)
        if max(x, y) <= 32767:
            return "click", button, x, y
    return None


def is_desktop_input(command: str) -> bool:
    """Allow only one guest key or one absolute left or right tablet click."""
    return _parse_input(command) is not None


def _require_files(*paths):
    for path in paths:
        if not path.is_file() or not path.stat().st_size:
            raise FileNotFoundError(f"Missing or empty desktop VM file: {path}")


def drive_path(path):
    # QEMU parses commas in -drive as field separators.
    return path.as_posix().replace(",", ",,")


def _managed_file(path):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    if (not stat.S_ISREG(info.st_mode) or info.st_nlink != 1
            or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
        raise ValueError(f"Expected an unlinked regular VM file: {path.name}")
    return True


def _custom_plan(profile, emulator):
    from tools.vm_library import load_machine

    machine = load_machine(profile)
    disk, iso = machine["disk"], machine["iso"]
    cpus, memory = machine["cpus"], machine["memory_mb"]
    if (machine["id"] != profile or disk.parent.name != profile or not disk.is_absolute()
            or disk.name != "disk.qcow2" or type(cpus) is not int or not 1 <= cpus <= 64
            or type(memory) is not int or not 512 <= memory <= 262144):
        raise ValueError("Invalid VM settings.")
    if iso is not None and (not iso.is_absolute() or iso.suffix.lower() != ".iso"):
        raise ValueError("Expected a local ISO file.")
    # Keep the code and variable store from the same OVMF distribution.
    package = BUILD / "m22/edk/usr/share/OVMF"
    firmware, template = package / "OVMF_CODE_4M.fd", package / "OVMF_VARS_4M.fd"
    variables = disk.with_name("uefi-vars.fd")
    _require_files(emulator, firmware, template, disk)
    _managed_file(disk)
    if (firmware.stat().st_size + template.stat().st_size != 4 << 20 or
            (_managed_file(variables) and variables.stat().st_size != template.stat().st_size)):
        raise ValueError("Unexpected UEFI firmware or variable store size.")
    # Only fixed devices, validated integers and local paths reach QEMU.
    # Never interpolate a user-supplied display name in a QEMU option.
    args = [str(emulator), "-name", profile, "-machine", "q35", "-accel", "whpx",
            "-cpu", "qemu64,-svm,+ssse3,+sse4.1,+sse4.2,+popcnt,+cx16,+aes",
            "-smp", f"{cpus},sockets=1,cores={cpus},threads=1", "-m", str(memory),
            "-nodefaults", "-nic", "none", "-display", "none", "-S", "-qmp", "stdio",
            "-device", "VGA", "-device", "qemu-xhci", "-device", "usb-tablet",
            "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={drive_path(firmware)}",
            "-drive", f"if=pflash,unit=1,format=raw,file={drive_path(variables)}",
            "-drive", f"if=none,id=system,format=qcow2,file={drive_path(disk)}",
            "-device", f"nvme,drive=system,serial=XSX{profile[3:19]},bootindex={2 if iso else 1}"]
    if iso is not None:
        _require_files(iso)
        args += ["-drive", f"if=none,id=installer,media=cdrom,format=raw,readonly=on,file={drive_path(iso)}",
                 "-device", "ide-cd,drive=installer,bootindex=1"]
    return args, template, variables


@contextmanager
def _claim_machine(template, variables):
    # Windows has no Linux OFD image locking. Hold a per-machine byte lock
    # across firmware preparation and the lifetime of this Workstation guest.
    import msvcrt

    lock = variables.with_name("power.lock")
    _managed_file(lock)
    with lock.open("a+b") as handle:
        handle.seek(0)
        try:
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError as exc:
            raise RuntimeError("This VM is already in use.") from exc
        if not _managed_file(variables):
            data = template.read_bytes()
            with variables.open("xb") as dest:
                dest.write(data)
        yield  # Closing the handle releases the lock, also on process exit.


def _launch_plan(profile):
    emulator = BUILD / "qemu/qemu-system-x86_64.exe"
    if CUSTOM.fullmatch(profile):
        return _custom_plan(profile, emulator)
    if profile not in PROFILES:
        raise ValueError("Unknown desktop guest.")
    windows = profile == "windows"
    firmware = BUILD / "qemu/share/edk2-x86_64-code.fd"
    disk = BUILD / ("m16/windows.qcow2" if windows else "ubuntu-xsx.qcow2")
    recovery = BUILD / "recovery.ntfs"
    _require_files(emulator, firmware, disk)
    if not windows:
        _require_files(recovery)

    cpu = "qemu64,-svm,+ssse3,+sse4.1,+sse4.2,+popcnt,+cx16,+aes" if windows else "max"
    args = [str(emulator), "-name", f"XSX Workstation / {profile}",
            "-machine", "q35", "-accel", "whpx", "-cpu", cpu,
            "-smp", "8,sockets=1,cores=8,threads=1", "-m", "6144" if windows else "16384",
            "-nodefaults", "-nic", "none", "-display", "none", "-S", "-qmp", "stdio",
            "-device", "qemu-xhci", "-device", "usb-tablet",
            "-drive", f"if=none,id=system,format=qcow2,snapshot=on,file={drive_path(disk)}"]
    if windows:
        args += ["-device", "VGA", "-bios", "firmware.fd", "-rtc", "base=localtime",
                 "-device", "nvme,drive=system,serial=XSX16WINDOWS,bootindex=1"]
    else:
        args += ["-device", "virtio-vga",
                 "-drive", f"if=pflash,format=raw,readonly=on,file={drive_path(firmware)}",
                 "-device", "nvme,drive=system,serial=XSXUBUNTU,bootindex=1",
                 "-drive", f"if=none,id=osu1,format=raw,readonly=on,file={drive_path(recovery)}",
                 "-device", "nvme,drive=osu1,serial=XSXOSU1"]
    return args, firmware, None


def launch_args(profile):
    args, firmware, _ = _launch_plan(profile)
    return args, firmware


class Qmp:
    """Windows select() cannot wait on subprocess pipes. Bound each QMP wait instead."""

    def __init__(self, vm):
        self.vm = vm
        self.replies = queue.Queue()
        self.guest_shutdown = threading.Event()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        try:
            while raw := self.vm.stdout.readline(65537):
                if len(raw) > 65536 or not raw.endswith(b"\n"):
                    raise ValueError("Invalid QMP reply length.")
                reply = json.loads(raw)
                if not isinstance(reply, dict):
                    raise ValueError("Invalid QMP reply.")
                if (reply.get("event") == "SHUTDOWN" and isinstance(reply.get("data"), dict)
                        and reply["data"].get("guest") is True):
                    self.guest_shutdown.set()
                if "event" not in reply:
                    self.replies.put(reply)
        except (OSError, ValueError) as exc:
            self.replies.put(exc)
        finally:
            self.replies.put(EOFError("QEMU closed its control channel."))

    def reply(self):
        try:
            reply = self.replies.get(timeout=8)
        except queue.Empty:
            raise TimeoutError("QEMU did not respond.") from None
        if isinstance(reply, Exception):
            raise reply
        if "error" in reply:
            raise RuntimeError(f"QEMU error: {reply['error']}")
        return reply

    def call(self, action, **args):
        request = {"execute": action, "arguments": args}
        self.vm.stdin.write(json.dumps(request).encode("ascii") + b"\n")
        self.vm.stdin.flush()
        result = self.reply()
        if "return" not in result:
            raise ValueError("Expected a QMP response.")
        return result["return"]

    def send_input(self, command):
        parsed = _parse_input(command)
        if not parsed:
            return
        if parsed[0] == "key":
            self.call("send-key", keys=[{"type": "qcode", "data": parsed[1]}])
            return
        _, button, x, y = parsed
        self.call("input-send-event", events=[
            {"type": "abs", "data": {"axis": "x", "value": x}},
            {"type": "abs", "data": {"axis": "y", "value": y}},
            {"type": "btn", "data": {"button": button, "down": True}},
        ])
        self.call("input-send-event", events=[
            {"type": "btn", "data": {"button": button, "down": False}},
        ])

    def set_paused(self, paused):
        self.call("stop" if paused else "cont")
        state = self.call("query-status")
        running = not paused
        if not isinstance(state, dict) or state.get("running") is not running:
            raise RuntimeError("QEMU did not change power state.")
        send("state", "paused" if paused else "running")


def read_commands(source, commands, persistent=False):
    final = "disconnected" if persistent else "stop"
    try:
        while raw := source.readline(129):
            if len(raw) > 128 or not raw.endswith(b"\n"):
                raise ValueError("Invalid VM command.")
            command = raw[:-1].decode("ascii")
            if command == "stop":
                final = "stop"
                break
            commands.put(command)
    except (OSError, ValueError) as exc:
        commands.put(exc)
    finally:
        commands.put(final)  # EOF also releases the VM but cannot authorize a forced kill.


def stream(vm, work, commands, *, persistent=False):
    control = Qmp(vm)
    if "QMP" not in control.reply():
        raise RuntimeError("Missing QEMU greeting.")
    control.call("qmp_capabilities")
    try:
        return _display_loop(vm, work, commands, control, persistent)
    except (EOFError, BrokenPipeError):
        # A guest may finish ACPI shutdown during the next screendump.
        # Confirm its QMP event and successful exit before accepting EOF.
        if not persistent or not control.guest_shutdown.wait(0.5):
            raise
        try:
            code = vm.wait(timeout=5)
        except subprocess.TimeoutExpired:
            raise RuntimeError("QEMU did not finish the guest shutdown.") from None
        if code:
            raise RuntimeError(f"QEMU stopped unexpectedly ({code}).")


def _display_loop(vm, work, commands, control, persistent):
    paused = False
    control.set_paused(paused)
    frame_path = work / "screen.ppm"
    last_frame = None
    next_frame = 0
    while vm.poll() is None:
        try:
            command = commands.get(timeout=max(0, next_frame - time.monotonic()))
        except queue.Empty:
            command = None
        if isinstance(command, Exception):
            raise command
        if command == "stop":
            return True
        if command == "disconnected":
            return False
        if command == "shutdown" and persistent:
            if paused:
                control.set_paused(False)
                paused = False
            control.call("system_powerdown")
            send("log", "Requested ACPI shutdown. Waiting for the guest to power off.\n")
            continue
        if command in ("pause", "resume") and paused != (command == "pause"):
            paused = command == "pause"
            control.set_paused(paused)
            next_frame = 0
        elif command and not paused:
            control.send_input(command)
        if time.monotonic() < next_frame:
            continue
        next_frame = time.monotonic() + (0.5 if paused else 0.1)
        if not paused:
            control.call("screendump", filename=frame_path.name, format="ppm")
            if frame_path.stat().st_size > 4096 * 4096 * 3 + 64:
                raise ValueError("Oversized desktop display.")
            frame = frame_path.read_bytes()
            if frame != last_frame:
                send("frame", frame)
                last_frame = frame
    if vm.returncode:
        raise RuntimeError(f"QEMU stopped unexpectedly ({vm.returncode}).")


def shutdown(vm, *, force=True):
    if vm.poll() is None:
        try:
            vm.stdin.write(b'{"execute":"quit"}\n')
            vm.stdin.flush()
            vm.wait(timeout=3 if force else None)
        except (OSError, subprocess.TimeoutExpired):
            if force:
                vm.kill()
            vm.wait()


def run(profile, dry_run=False):
    args, firmware, variables = _launch_plan(profile)
    mode = "Persistent disk and UEFI settings" if variables else "Snapshot mode"
    if dry_run:
        send("log", f"{profile} VM files found. {mode}, no network.")
        return
    if sys.platform != "win32":
        raise RuntimeError("Run this guest from Windows.")
    with ExitStack() as resources:
        if variables:
            resources.enter_context(_claim_machine(firmware, variables))
        folder = resources.enter_context(tempfile.TemporaryDirectory(prefix="xsx-desktop-"))
        work = Path(folder)
        if profile == "windows":
            (work / "firmware.fd").write_bytes(firmware.read_bytes().rjust(4 << 20, b"\xff"))
        env = dict(os.environ, TMP=folder, TEMP=folder, TMPDIR=folder)
        send("log", f"{profile} VM. {mode}. Networking is off.\n")
        with subprocess.Popen(args, cwd=work, env=env, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as vm:
            force = not variables
            try:
                commands = queue.Queue(maxsize=32)
                # Read the unbuffered pipe so interpreter shutdown cannot block on its buffer lock.
                source = getattr(sys.stdin.buffer, "raw", sys.stdin.buffer)
                threading.Thread(target=read_commands, args=(source, commands, bool(variables)), daemon=True).start()
                if variables:
                    force = stream(vm, work, commands, persistent=True) is True
                else:
                    stream(vm, work, commands)
            finally:
                shutdown(vm, force=force)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", help="ubuntu, windows, or a registered Workstation machine ID")
    parser.add_argument("--dry-run", action="store_true", help="Check files without starting QEMU or writing VM state.")
    args = parser.parse_args()
    try:
        run(args.profile, args.dry_run)
    except (OSError, ValueError, RuntimeError, EOFError) as exc:
        send("error", str(exc))
        return 1
    finally:
        send("state", "stopped")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except BrokenPipeError:
        with open(os.devnull, "wb") as sink:
            os.dup2(sink.fileno(), sys.stdout.fileno())

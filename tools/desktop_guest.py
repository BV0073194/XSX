"""Display an existing Windows or Ubuntu disk in an isolated Workstation session."""
import argparse
import json
import os
from pathlib import Path
import queue
import re
from string import ascii_lowercase, digits
import subprocess
import sys
import tempfile
import threading
import time

from tools.vm_guest import BUILD, KEYS, send


PROFILES = ("ubuntu", "windows")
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


def launch_args(profile):
    if profile not in PROFILES:
        raise ValueError("Unknown desktop guest.")
    windows = profile == "windows"
    emulator = BUILD / "qemu/qemu-system-x86_64.exe"
    firmware = BUILD / "qemu/share/edk2-x86_64-code.fd"
    disk = BUILD / ("m16/windows.qcow2" if windows else "ubuntu-xsx.qcow2")
    recovery = BUILD / "recovery.ntfs"
    required = [emulator, firmware, disk]
    if not windows:
        required.append(recovery)
    for path in required:
        if not path.is_file() or not path.stat().st_size:
            raise FileNotFoundError(f"Missing or empty desktop VM file: {path}")

    def drive_path(path):
        # QEMU parses commas in -drive as field separators.
        return path.as_posix().replace(",", ",,")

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
    return args, firmware


class Qmp:
    """Windows select() cannot wait on subprocess pipes. Bound each QMP wait instead."""

    def __init__(self, vm):
        self.vm = vm
        self.replies = queue.Queue()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        try:
            while raw := self.vm.stdout.readline(65537):
                if len(raw) > 65536 or not raw.endswith(b"\n"):
                    raise ValueError("Invalid QMP reply length.")
                reply = json.loads(raw)
                if not isinstance(reply, dict):
                    raise ValueError("Invalid QMP reply.")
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


def read_commands(source, commands):
    try:
        while raw := source.readline(129):
            if len(raw) > 128 or not raw.endswith(b"\n"):
                raise ValueError("Invalid VM command.")
            command = raw[:-1].decode("ascii")
            if command == "stop":
                break
            commands.put(command)
    except (OSError, ValueError) as exc:
        commands.put(exc)
    finally:
        commands.put("stop")  # A closed parent pipe must also release QEMU.


def stream(vm, work, commands):
    control = Qmp(vm)
    if "QMP" not in control.reply():
        raise RuntimeError("Missing QEMU greeting.")
    control.call("qmp_capabilities")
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
            return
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


def shutdown(vm):
    if vm.poll() is None:
        try:
            vm.stdin.write(b'{"execute":"quit"}\n')
            vm.stdin.flush()
            vm.wait(timeout=3)
        except (OSError, subprocess.TimeoutExpired):
            vm.kill()
            vm.wait()


def run(profile, dry_run=False):
    args, firmware = launch_args(profile)
    if dry_run:
        send("log", f"{profile} VM files found. Snapshot mode, no network.")
        return
    if sys.platform != "win32":
        raise RuntimeError("Run this guest from Windows.")
    with tempfile.TemporaryDirectory(prefix="xsx-desktop-") as folder:
        work = Path(folder)
        if profile == "windows":
            (work / "firmware.fd").write_bytes(firmware.read_bytes().rjust(4 << 20, b"\xff"))
        env = dict(os.environ, TMP=folder, TEMP=folder, TMPDIR=folder)
        send("log", f"{profile} VM. Disk changes are discarded on stop. Networking is off.\n")
        with subprocess.Popen(args, cwd=work, env=env, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)) as vm:
            try:
                commands = queue.Queue(maxsize=32)
                # Read the unbuffered pipe so interpreter shutdown cannot block on its buffer lock.
                source = getattr(sys.stdin.buffer, "raw", sys.stdin.buffer)
                threading.Thread(target=read_commands, args=(source, commands), daemon=True).start()
                stream(vm, work, commands)
            finally:
                shutdown(vm)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=PROFILES)
    parser.add_argument("--dry-run", action="store_true", help="Check fixed paths without opening a guest disk.")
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

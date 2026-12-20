"""Stream the two fixed, signed research guests from WSL to the Windows console."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time
import zlib


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
QEMU = BUILD / "m22/q/usr"
EMULATOR = QEMU / "bin/qemu-system-x86_64"
OVMF = BUILD / "m22/edk/usr/share/OVMF/OVMF.fd"
KEYS = {"up", "down", "left", "right", "ret", "esc", "spc", "tab"}


def send(kind, value):
    """A frame has exactly size binary bytes immediately after the header LF."""
    header = {"kind": kind, "value": value}
    payload = b""
    if kind == "frame":
        payload = zlib.compress(value, 1)
        header = {"kind": kind, "size": len(payload)}
    sys.stdout.buffer.write(json.dumps(header).encode("ascii") + b"\n" + payload)
    sys.stdout.buffer.flush()


def qmp_reply(vm):
    # Unbuffered stdin/stdout allow select to see every response after an event.
    while select.select([vm.stdout], [], [], 8)[0]:
        raw = vm.stdout.readline(65536)
        if not raw:
            raise RuntimeError("QEMU closed its control channel.")
        reply = json.loads(raw)
        if "error" in reply:
            raise RuntimeError(reply["error"]["desc"])
        if "event" not in reply:
            return reply
    raise TimeoutError("QEMU did not respond.")


def qmp(vm, action, **args):
    vm.stdin.write(json.dumps({"execute": action, "arguments": args}).encode("ascii") + b"\n")
    return qmp_reply(vm)["return"]


def verify(tag, trace, digest, frame):
    # Apply the same trace and pixel checks used by firmware/signed/boot.py.
    from firmware.signed.boot_display import read_frame, verify_frame

    markers = ["Modified kernel rejected", "Signed kernel verified", digest, f"{tag} kernel entry",
               f"{tag} ExitBootServices OK", f"{tag} INT3 resumed", "XSX PASS"]
    if tag == "M12":
        markers.extend([*(f"CPU {i}" for i in range(8)), "8 OF 8 PROCESSORS ONLINE",
                        "UPDATER XVD", "SCARLETTHOST XVD", "SYSTEM XVD",
                        "NVME READS    RECOVERY CHECK COMPLETE"])
    for marker in markers:
        if marker not in trace:
            raise ValueError(f"Missing {tag} boot evidence: {marker}")
    verify_frame(tag, *read_frame(io.BytesIO(frame)))


def stream(vm, work, tag, digest):
    if "QMP" not in qmp_reply(vm):
        raise RuntimeError("Missing QEMU greeting.")
    qmp(vm, "qmp_capabilities")
    qmp(vm, "cont")
    send("state", "running")
    frame_path = work / "screen.ppm"
    trace_path = work / "boot.log"
    trace = ""
    last_frame = None
    commands = b""
    paused = verified = False
    next_frame = 0
    deadline = time.monotonic() + 40
    while True:
        if vm.poll() is not None:
            raise RuntimeError(f"QEMU stopped unexpectedly ({vm.returncode}).")
        if select.select([sys.stdin], [], [], max(0, next_frame - time.monotonic()))[0]:
            data = os.read(sys.stdin.fileno(), 1024)
            if not data:
                return
            commands += data
            while b"\n" in commands:
                line, _, commands = commands.partition(b"\n")
                command = line.decode("ascii").strip()
                if command == "stop":
                    return
                if command in ("pause", "resume"):
                    if paused == (command == "pause"):
                        continue
                    paused = command == "pause"
                    if paused:
                        paused_at = time.monotonic()
                    else:
                        deadline += time.monotonic() - paused_at
                    qmp(vm, "stop" if paused else "cont")
                    if qmp(vm, "query-status")["running"] == paused:
                        raise RuntimeError("QEMU did not change power state.")
                    send("state", "paused" if paused else "running")
                    next_frame = 0
                elif not paused and command.startswith("key ") and command[4:] in KEYS:
                    qmp(vm, "send-key", keys=[{"type": "qcode", "data": command[4:]}])
            if len(commands) > 128:
                raise ValueError("Invalid VM command.")
        now = time.monotonic()
        if now < next_frame:
            continue
        next_frame = now + (0.5 if verified or paused else 0.1)
        if paused:
            continue
        if not verified:
            current = trace_path.read_text(errors="replace")
            if current != trace:
                send("log", current[len(trace):])
                trace = current
            if "BLOCKED:" in trace:
                raise RuntimeError("The signed research kernel was rejected.")
            if now > deadline:
                raise TimeoutError(f"{tag} boot did not complete within 40 seconds.")
        # QMP returns only once the new PPM has been written in our private directory.
        qmp(vm, "screendump", filename="screen.ppm", format="ppm")
        frame = frame_path.read_bytes()
        if frame != last_frame:
            send("frame", frame)
            last_frame = frame
        if not verified and "XSX PASS" in trace:
            verify(tag, trace, digest, frame)
            send("verified", f"{tag} signed kernel and display verified.")
            verified = True


def run(profile, dry_run=False):
    if sys.platform != "linux":
        raise RuntimeError("Run this guest through WSL Ubuntu.")
    lab = BUILD / "m12" if profile == "m12" else BUILD
    paths = [EMULATOR, OVMF, lab / "signed-esp.img", lab / "lab-kernel.efi"]
    if profile == "m12":
        paths.append(BUILD / "recovery.ntfs")
    for path in paths:
        if not path.is_file():
            raise FileNotFoundError(f"Missing research VM file: {path}")
    if dry_run:
        send("log", f"{profile.upper()} research VM files found.")
        return
    digest = hashlib.sha256((lab / "lab-kernel.efi").read_bytes()).hexdigest().upper()
    # A 1280-by-800 PPM is 3 MB. Keep recurring screendumps off the WSL disk.
    temp_root = "/dev/shm" if os.access("/dev/shm", os.W_OK | os.X_OK) else None
    with tempfile.TemporaryDirectory(prefix="xsx-console-", dir=temp_root) as folder:
        work = Path(folder)
        (work / "firmware.fd").write_bytes(OVMF.read_bytes().rjust(4 << 20, b"\xff"))
        (work / "signed.img").symlink_to(lab / "signed-esp.img")
        args = [EMULATOR, "-L", QEMU / "share/qemu", "-L", QEMU / "share/seabios",
                "-machine", "q35", "-accel", "tcg", "-smp", "8" if profile == "m12" else "1",
                "-m", "1024", "-nodefaults", "-nic", "none", "-display", "none",
                "-device", "VGA", "-bios", "firmware.fd", "-no-reboot", "-S", "-qmp", "stdio",
                "-drive", "if=none,id=esp,format=raw,readonly=on,file=signed.img",
                "-device", "virtio-blk-pci,drive=esp,bootindex=1",
                "-chardev", "file,id=trace,path=boot.log",
                "-device", "isa-debugcon,iobase=0x402,chardev=trace",
                "-device", "isa-debug-exit,iobase=0xf4,iosize=4"]
        if profile == "m12":
            (work / "recovery.ntfs").symlink_to(BUILD / "recovery.ntfs")
            args += ["-drive", "if=none,id=media,format=raw,readonly=on,file=recovery.ntfs",
                     "-device", "nvme,drive=media,serial=XSX12"]
        env = dict(os.environ, LD_LIBRARY_PATH=str(QEMU / "lib/x86_64-linux-gnu"))
        with subprocess.Popen(args, cwd=work, env=env, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, bufsize=0) as vm:
            try:
                stream(vm, work, profile.upper(), digest)
            finally:
                if vm.poll() is None:
                    try:
                        vm.stdin.write(b'{"execute":"quit"}\n')
                        vm.wait(timeout=3)
                    except (BrokenPipeError, subprocess.TimeoutExpired):
                        vm.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=("m11", "m12"))
    parser.add_argument("--dry-run", action="store_true", help="Check fixed guest file paths without starting QEMU")
    args = parser.parse_args()
    sys.path.insert(0, str(ROOT))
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
        # The UI disconnected. The VM has already been reaped in run().
        with open(os.devnull, "wb") as sink:
            os.dup2(sink.fileno(), sys.stdout.fileno())

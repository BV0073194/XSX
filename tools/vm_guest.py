"""Stream fixed, signed research guests from WSL to the Windows console."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import select
import shutil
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
PROFILES = {"m11": "M11", "m12": "M12", "ssd": "M15"}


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


def completion(tag):
    return "M15 SSD PASS" if tag == "M15" else "XSX PASS"


def verify(tag, trace, digest, frame):
    # Retain the trace and pixel checks from both signed boot scripts.
    from firmware.signed.boot_display import read_frame, verify_frame

    markers = ["Modified kernel rejected", "Signed kernel verified", digest, f"{tag} kernel entry",
               f"{tag} ExitBootServices OK", f"{tag} INT3 resumed", completion(tag)]
    if tag in ("M12", "M15"):
        markers.extend([*(f"CPU {i}" for i in range(8)), "8 OF 8 PROCESSORS ONLINE"])
    if tag == "M12":
        markers.extend(["UPDATER XVD", "SCARLETTHOST XVD", "SYSTEM XVD",
                        "NVME READS    RECOVERY CHECK COMPLETE"])
    if tag == "M15":
        if "M15 INSTALL PASS" in trace:
            raise ValueError("Unexpected installer trace during SSD cold boot")
        markers.extend(["PRIMARY AND BACKUP GPT VERIFIED", "SOURCE    INTERNAL SSD",
                        "COLD BOOT COMPLETE    SIGNED KERNEL ONLINE"])
    for marker in markers:
        if marker not in trace:
            raise ValueError(f"Missing {tag} boot evidence: {marker}")
    verify_frame("cold" if tag == "M15" else tag, *read_frame(io.BytesIO(frame)))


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
    timeout = 50 if tag == "M15" else 40
    deadline = time.monotonic() + timeout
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
            if "STOP   ERROR" in trace:
                raise RuntimeError(f"{tag} firmware reported an error. See the boot log.")
            if now > deadline:
                raise TimeoutError(f"{tag} boot did not complete within {timeout} seconds.")
        # QMP returns only once the new PPM has been written in our private directory.
        qmp(vm, "screendump", filename="screen.ppm", format="ppm")
        frame = frame_path.read_bytes()
        if frame != last_frame:
            send("frame", frame)
            last_frame = frame
        if not verified and completion(tag) in trace:
            verify(tag, trace, digest, frame)
            send("verified", f"{tag} signed kernel and display verified.")
            verified = True


def installed_digest(folder):
    disk, record = folder / "internal.qcow2", folder / "digest.txt"
    if not folder.exists():
        raise FileNotFoundError("No installed M15 lab SSD. Run ssd-install.cmd from the project root first.")
    if (folder.is_symlink() or any(not p.is_file() or p.is_symlink() for p in (disk, record))
            or not disk.stat().st_size):
        raise ValueError("Incomplete M15 installation. Check build/m15/ssd/internal.qcow2 and digest.txt.")
    # Rebuilding the current source does not update an already installed SSD.
    if record.stat().st_size != 64:
        raise ValueError("Invalid installed kernel digest")
    digest = record.read_text(encoding="ascii")
    if any(c not in "0123456789ABCDEF" for c in digest):
        raise ValueError("Invalid installed kernel digest")
    return digest


def cold_drive(folder, work):
    # QEMU's NVMe device can write to this private copy. The installed disk
    # is never opened by the emulator, and no installer or recovery disk is attached.
    disk = work / "internal.qcow2"
    shutil.copyfile(folder / disk.name, disk)
    info = json.loads(subprocess.check_output(["qemu-img", "info", "-f", "qcow2", "--output=json", disk]))
    if (info.get("format") != "qcow2" or info.get("virtual-size") != 10**12
            or "backing-filename" in info or "data-file" in info.get("format-specific", {}).get("data", {})):
        raise ValueError("Expected a standalone 1 TB M15 research SSD")
    subprocess.run(["qemu-img", "check", "-f", "qcow2", disk], stdout=subprocess.DEVNULL, check=True)
    return ["-drive", "if=none,id=internal,format=qcow2,file=internal.qcow2",
            "-device", "nvme,drive=internal,serial=XSX15LAB,bootindex=1"]


def run(profile, dry_run=False):
    if sys.platform != "linux":
        raise RuntimeError("Run this guest through WSL Ubuntu.")
    tag = PROFILES[profile]
    ssd = profile == "ssd"
    lab = BUILD / "m15/ssd" if ssd else BUILD / "m12" if profile == "m12" else BUILD
    paths = [EMULATOR, OVMF]
    if ssd:
        digest = installed_digest(lab)
        if not shutil.which("qemu-img"):
            raise FileNotFoundError("The M15 SSD check requires qemu-img in WSL Ubuntu.")
    else:
        paths.extend([lab / "signed-esp.img", lab / "lab-kernel.efi"])
    if profile == "m12":
        paths.append(BUILD / "recovery.ntfs")
    for path in paths:
        if not path.is_file():
            raise FileNotFoundError(f"Missing research VM file: {path}")
    if dry_run:
        send("log", f"{tag} research VM files found.")
        return
    if not ssd:
        digest = hashlib.sha256((lab / "lab-kernel.efi").read_bytes()).hexdigest().upper()
    # A 1280-by-800 PPM is 3 MB. Keep recurring screendumps off the WSL disk.
    temp_root = "/dev/shm" if not ssd and os.access("/dev/shm", os.W_OK | os.X_OK) else None
    with tempfile.TemporaryDirectory(prefix="xsx-console-", dir=temp_root) as folder:
        work = Path(folder)
        (work / "firmware.fd").write_bytes(OVMF.read_bytes().rjust(4 << 20, b"\xff"))
        args = [EMULATOR, "-L", QEMU / "share/qemu", "-L", QEMU / "share/seabios",
                "-machine", "q35", "-accel", "tcg", "-smp", "1" if profile == "m11" else "8",
                "-m", "3072" if ssd else "1024", "-nodefaults", "-nic", "none", "-display", "none",
                "-device", "VGA", "-bios", "firmware.fd", "-no-reboot", "-S", "-qmp", "stdio",
                "-chardev", "file,id=trace,path=boot.log",
                "-device", "isa-debugcon,iobase=0x402,chardev=trace",
                "-device", "isa-debug-exit,iobase=0xf4,iosize=4"]
        if ssd:
            args += ["-cpu", "max", *cold_drive(lab, work)]
            send("log", "M15 cold boot from a temporary copy of the installed research SSD.")
        else:
            (work / "signed.img").symlink_to(lab / "signed-esp.img")
            args += ["-drive", "if=none,id=esp,format=raw,readonly=on,file=signed.img",
                     "-device", "virtio-blk-pci,drive=esp,bootindex=1"]
        if profile == "m12":
            (work / "recovery.ntfs").symlink_to(BUILD / "recovery.ntfs")
            args += ["-drive", "if=none,id=media,format=raw,readonly=on,file=recovery.ntfs",
                     "-device", "nvme,drive=media,serial=XSX12"]
        env = dict(os.environ, LD_LIBRARY_PATH=str(QEMU / "lib/x86_64-linux-gnu"))
        with subprocess.Popen(args, cwd=work, env=env, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, bufsize=0) as vm:
            try:
                stream(vm, work, tag, digest)
            finally:
                if vm.poll() is None:
                    try:
                        vm.stdin.write(b'{"execute":"quit"}\n')
                        vm.wait(timeout=3)
                    except (BrokenPipeError, subprocess.TimeoutExpired):
                        vm.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=PROFILES)
    parser.add_argument("--dry-run", action="store_true", help="Check fixed guest file paths without starting QEMU")
    args = parser.parse_args()
    sys.path.insert(0, str(ROOT))
    try:
        run(args.profile, args.dry_run)
    except (OSError, ValueError, RuntimeError, EOFError, subprocess.CalledProcessError) as exc:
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

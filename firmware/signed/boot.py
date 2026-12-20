"""Boot the development kernel with an optional read-only recovery image."""
from pathlib import Path
import hashlib
import subprocess
import sys
import time
from boot_display import check_display

build = Path(__file__).resolve().parents[2] / "build"
platform = "--platform" in sys.argv
lab = build / "m12" if platform else build
tag = "M12" if platform else "M11"
rom = (build / "qemu/share/edk2-x86_64-code.fd").read_bytes()
(build / "m11.fd").write_bytes(rom.rjust(4 << 20, b"\xff"))


def boot(reject=False, visible=False):
    name = "rejected" if reject else "signed"
    log = lab / (name + ("-show.log" if visible else "-test.log"))
    log.write_bytes(b"")
    cmd = [
        build / "qemu/qemu-system-x86_64.exe", "-name", "XSX-VM  /  Milestone 11  /  Signed kernel",
        "-machine", "q35", "-accel", "tcg", "-smp", "1", "-m", "1024",
        "-nodefaults", "-nic", "none", "-display", "sdl" if visible else "none",
        "-device", "VGA", "-bios", "m11.fd", "-no-reboot",
        "-drive", f"if=none,id=esp,format=raw,readonly=on,file={name}-esp.img",
        "-device", "virtio-blk-pci,drive=esp,bootindex=1",
        "-chardev", f"file,id=trace,path={log.name}",
        "-device", "isa-debugcon,iobase=0x402,chardev=trace",
        "-device", "isa-debug-exit,iobase=0xf4,iosize=4", "-monitor", "stdio"
    ]
    if platform:
        cmd[2] = "XSX-VM  /  Milestone 12  /  Eight CPU recovery lab"
        cmd[cmd.index("-smp")+1] = "8"
        cmd[cmd.index("-drive")+1] = f"if=none,id=esp,format=raw,readonly=on,file=m12/{name}-esp.img"
        cmd[cmd.index("-chardev")+1] = f"file,id=trace,path=m12/{log.name}"
        cmd += ["-drive", "if=none,id=media,format=raw,readonly=on,file=recovery.ntfs",
                "-device", "nvme,drive=media,serial=XSX12"]
    with subprocess.Popen(cmd, cwd=build, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL) as vm:
        try:
            deadline = time.monotonic() + 40
            while True:
                trace = log.read_text(errors="replace")
                if vm.poll() is not None or "XSX PASS" in trace or time.monotonic() > deadline:
                    break
                time.sleep(.2)
            print(trace[trace.rfind("  XSX-VM"):], flush=True)
            if reject:
                if vm.returncode != 5 or "BLOCKED: invalid kernel signature" not in trace or f"{tag} kernel entry" in trace:
                    raise RuntimeError("Negative boot test failed")
                return
            digest = hashlib.sha256((lab/"lab-kernel.efi").read_bytes()).hexdigest().upper()
            for marker in ["Modified kernel rejected", digest, f"{tag} kernel entry",
                           f"{tag} ExitBootServices OK", f"{tag} INT3 resumed", "XSX PASS"]:
                if marker not in trace:
                    raise RuntimeError(f"Missing {marker}, see {log}")
            if platform:
                for marker in [*(f"CPU {i}" for i in range(8)), "UPDATER XVD", "SCARLETTHOST XVD",
                               "SYSTEM XVD", "NVME READS    RECOVERY CHECK COMPLETE"]:
                    if marker not in trace:
                        raise RuntimeError(f"Missing {marker}")
            vm.stdin.write(b"screendump m12/screen.png -f png\n" if platform else b"screendump m11.png -f png\n")
            vm.stdin.flush()
            if visible:
                vm.wait()
            else:
                check_display(vm, build, tag, lab / ("screen.png" if platform else "m11.png"))
        finally:
            if vm.poll() is None:
                vm.stdin.write(b"quit\n")
                vm.stdin.flush()
                try:
                    vm.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    vm.kill()


if "--test" in sys.argv:
    boot(reject=True)
    boot()
else:
    boot(visible=True)

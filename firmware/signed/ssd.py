"""Install to a new file-backed NVMe SSD and cold boot with that disk alone."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import time
from boot_display import check_display

build = Path(__file__).resolve().parents[2] / "build"
lab = build / "m15"
lab.mkdir(parents=True, exist_ok=True)
qemu = build / "qemu/qemu-system-x86_64.exe"
image_tool = build / "qemu/qemu-img.exe"
parser = argparse.ArgumentParser()
parser.add_argument("--test", action="store_true", help="Run both phases on a temporary SSD")
parser.add_argument("--boot", action="store_true", help="Boot the persistent SSD without installing")
args = parser.parse_args()


def run(folder, installing):
    stage = "installer" if installing else "system"
    phase = "install" if installing else "cold"
    log = folder / (phase+".log")
    log.write_bytes(b"")
    rom = (build/"qemu/share/edk2-x86_64-code.fd").read_bytes()
    (folder/"rom.fd").write_bytes(rom.rjust(4 << 20, b"\xff"))
    cmd = [qemu, "-name", f"XSX-VM  /  M15  /  {phase.upper()}  /  Internal SSD",
           "-machine", "q35", "-accel", "tcg", "-cpu", "max", "-smp", "8", "-m", "3072",
           "-nodefaults", "-nic", "none", "-display", "none" if args.test else "sdl",
           "-device", "VGA", "-bios", "rom.fd", "-no-reboot", "-monitor", "stdio",
           "-device", "isa-debug-exit,iobase=0xf4,iosize=4",
           "-chardev", f"file,id=debug,path={log.name}",
           "-device", "isa-debugcon,iobase=0x402,chardev=debug"]
    if installing:
        cmd += ["-drive", "if=none,id=setup,format=raw,readonly=on,file=../installer/esp.img",
                "-device", "virtio-blk-pci,drive=setup,bootindex=1"]
    cmd += ["-drive", "if=none,id=internal,format=qcow2,file=internal.qcow2",
            "-device", "nvme,drive=internal,serial=XSX15LAB,bootindex="+("2" if installing else "1")]
    (folder/(phase+".json")).write_text(json.dumps(list(map(str,cmd)),indent=2))
    print("Installing signed kernel on blank SSD" if installing else "Cold boot with only the internal SSD attached",flush=True)
    with subprocess.Popen(cmd,cwd=folder,stdin=subprocess.PIPE,stdout=subprocess.DEVNULL) as vm:
        def send(command):
            vm.stdin.write((command+"\n").encode())
            vm.stdin.flush()
        try:
            end=time.monotonic()+50
            marker="M15 INSTALL PASS" if installing else "M15 SSD PASS"
            while time.monotonic()<end:
                trace=log.read_text(errors="replace")
                if marker in trace or vm.poll() is not None or "STOP   ERROR" in trace:
                    break
                time.sleep(.15)
            print(trace[-760:],flush=True)
            expected=(folder/"digest.txt").read_text() if not installing else digest(stage)
            for check in [marker, expected, "Signed kernel verified", "M15 ExitBootServices OK",
                          "8 OF 8 PROCESSORS ONLINE", "M15 INT3 resumed"]:
                if check not in trace:
                    raise RuntimeError(f"Missing {check}. See {log}")
            send(f"screendump {phase}.png -f png")
            if args.test:
                check_display(vm, folder, phase, folder / f"{phase}.png")
            if installing:
                if vm.wait(timeout=15)!=1:
                    raise RuntimeError(f"Installer exit {vm.returncode}: {log.read_text(errors='replace')[-180:]}")
            elif not args.test:
                vm.wait()
        finally:
            if vm.poll() is None:
                send("quit")
                try:
                    vm.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    vm.kill()


def digest(stage):
    return hashlib.sha256((lab/stage/"lab-kernel.efi").read_bytes()).hexdigest().upper()


def install(folder):
    # Only create in a new, exclusively allocated directory. Never reuse a disk.
    folder.mkdir()
    disk=folder/"internal.qcow2"
    subprocess.run([image_tool,"create","-f","qcow2",disk,"1000000000000"],check=True)
    (folder/"digest.txt").write_text(digest("system"))
    run(folder,True)
    subprocess.run([image_tool,"check",disk],check=True)
    info=json.loads(subprocess.check_output([image_tool,"info","--output=json",disk]))
    if info["virtual-size"]!=10**12 or "backing-filename" in info:
        raise RuntimeError("Unexpected virtual disk configuration")
    print("Standalone SSD, allocated bytes",info["actual-size"],flush=True)
    run(folder,False)


if args.test:
    with tempfile.TemporaryDirectory(dir=lab) as tmp:
        # Keep the same relative path to the installer as persistent runs.
        temp=Path(tmp)
        (temp/"installer").mkdir()
        (temp/"installer/esp.img").write_bytes((lab/"installer/esp.img").read_bytes())
        install(temp/"test")
elif args.boot:
    target=lab/"ssd"
    if (target/"internal.qcow2").is_file():
        run(target,False)
    else:
        if target.exists():
            raise SystemExit(f"Incomplete SSD directory {target}; remove it before installing.")
        print("SSD directory",target,flush=True)
        install(target)
else:
    target=lab/"ssd"
    if target.exists():
        from uuid import uuid4
        target=lab/("demo-"+uuid4().hex[:12])
    print("SSD directory",target,flush=True)
    install(target)

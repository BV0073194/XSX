"""Unified Q35 boot menu. Keyboard control by default, optional demo and tests."""
import argparse
import subprocess
import time
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("--inspector", action="store_true")
parser.add_argument("--demo", action="store_true")
parser.add_argument("--test", choices=["2","3"])
args = parser.parse_args()
build = Path(__file__).resolve().parents[1] / "build"
mode = "m14" if args.inspector else "m13"
folder = build / mode
tag = args.test or "show"
rom = (build / "qemu/share/edk2-x86_64-code.fd").read_bytes()
(folder / f"{tag}.fd").write_bytes(rom.rjust(4 << 20, b"\xff"))
log = folder / f"{tag}.log"
log.write_bytes(b"")
cmd = [build/"qemu/qemu-system-x86_64.exe", "-name", "XSX-VM  /  Xbox recovery inspector" if args.inspector else "XSX-VM  /  Milestone 13  /  Boot manager",
       "-machine","q35","-accel","tcg","-cpu","max","-smp","8","-m","3072",
       "-nodefaults","-nic","none","-display","none" if args.test else "sdl",
       "-device","VGA","-bios",f"{mode}/{tag}.fd","-no-reboot",
       "-drive",f"if=none,id=pe,file={mode}/boot-menu.img,format=raw,snapshot=on",
       "-device","ide-hd,drive=pe,bus=ide.0,bootindex=1",
       "-drive","if=none,id=media,file=m13/recovery.img,format=raw,snapshot=on",
       "-device","nvme,drive=media,serial=XSX13",
       "-chardev",f"file,id=debug,path={mode}/{tag}.log","-device","isa-debugcon,iobase=0x402,chardev=debug",
       "-device","isa-debug-exit,iobase=0xf4,iosize=4","-monitor","stdio"]

if args.inspector:
    cmd += ["-serial", f"file:{mode}/scan.tsv"]

def trace():
    return log.read_text(errors="replace")

def send(command):
    vm.stdin.write((command+"\n").encode())
    vm.stdin.flush()

def wait_for(marker):
    deadline = time.monotonic()+45
    while marker not in trace():
        if vm.poll() is not None or time.monotonic()>deadline:
            raise RuntimeError(trace()[-750:])
        time.sleep(.2)

with subprocess.Popen(cmd, cwd=build, stdin=subprocess.PIPE,stdout=subprocess.DEVNULL) as vm:
    try:
        wait_for("M13 MENU READY")
        if args.test:
            send("sendkey "+args.test)
            wait_for("XSX PASS")
            expected = "8 OF 8 PROCESSORS ONLINE" if args.test=="2" else "M10 XVD headers read"
            if args.test == "2" and not all(s in trace() for s in
                    ("PARALLEL SUM VERIFIED", "0046 XVD FILES", "RECOVERY CHECK COMPLETE")):
                raise RuntimeError("Kernel workload or recovery enumeration failed")
            if expected not in trace():
                raise RuntimeError("Wrong boot target")
            print(trace()[-720:])
        elif args.demo:
            send(f"screendump {mode}/menu.png -f png")
            print("Starting the selected demo shortly.",flush=True)
            for _ in range(20 if args.inspector else 60):
                if vm.poll() is not None or "M13 " in trace().split("M13 MENU READY")[-1]:
                    break
                time.sleep(.2)
            else:
                send("sendkey 4" if args.inspector else "sendkey 1")
            for _ in range(360 if args.inspector else 48):
                if vm.poll() is not None:
                    break
                send(f"screendump {mode}/display.png -f png")
                if args.inspector and b"COMPLETE" in (folder/"scan.tsv").read_bytes():
                    time.sleep(2)
                    send(f"screendump {mode}/display.png -f png")
                    break
                time.sleep(5)
        if not args.test:
            vm.wait()
    finally:
        if vm.poll() is None:
            send("quit")
            try:
                vm.wait(timeout=5)
            except subprocess.TimeoutExpired:
                vm.kill()

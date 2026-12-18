"""Run an isolated WinPE VM with disposable SATA writes."""
import subprocess, sys
from pathlib import Path

build = Path(__file__).resolve().parents[1] / "build"
code = (build/"qemu/share/edk2-x86_64-code.fd").read_bytes()
(build/"pe/rom.fd").write_bytes(code.rjust(4<<20,b"\xff"))
args = [build/"qemu/qemu-system-x86_64.exe","-name","XSX-VM  /  Milestone 9  /  Windows PE",
        "-machine","q35","-accel","tcg","-cpu","max","-smp","2","-m","3072",
        "-nodefaults","-nic","none","-display","sdl","-device","VGA",
        "-bios","pe/rom.fd","-drive","if=none,id=pe,file=pe/sata.img,format=raw,snapshot=on",
        "-device","ide-hd,drive=pe,bus=ide.0,bootindex=1","-no-reboot",
        "-chardev","file,id=debug,path=pe/sata.log","-device","isa-debugcon,iobase=0x402,chardev=debug",
        "-monitor","none"]
sys.exit(subprocess.call(args, cwd=build))

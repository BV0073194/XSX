"""Milestone 16. Local QMP diagnostics and an isolated, persistent Windows VM."""
import argparse
import ctypes as ct
import json
import os
from pathlib import Path
import queue
import subprocess
import threading
import time

build = Path(__file__).resolve().parents[2] / "build"
folder = build / "m16"
folder.mkdir(parents=True, exist_ok=True)
qemu = build / "qemu/qemu-system-x86_64.exe"
disk = folder / "windows.qcow2"
parser = argparse.ArgumentParser()
backend = parser.add_mutually_exclusive_group()
backend.add_argument("--tcg", action="store_true", help="Use software emulation (default)")
backend.add_argument("--whpx", action="store_true", help="Experimental hardware acceleration")
parser.add_argument("--test", action="store_true", help="Exercise telemetry with a temporary lab disk")
parser.add_argument("--observe", action="store_true", help="Sample first-boot guest display for at most 180 seconds")
opts = parser.parse_args()
prefix = "test" if opts.test else "live"
accel = "whpx" if opts.whpx and not opts.test else "tcg"
firmware = folder / (prefix+".fd")
debug = folder / (prefix+"-efi.log")
errors = folder / (prefix+"-qemu.log")
telemetry = folder / (prefix+".jsonl")
events = queue.Queue()


def launch():
    if not opts.test and not disk.is_file():
        raise FileNotFoundError("Run python firmware/windows/prepare.py first")
    code = (build / "qemu/share/edk2-x86_64-code.fd").read_bytes()
    firmware.write_bytes(code.rjust(4 << 20, b"\xff"))
    debug.write_bytes(b"")
    cpu = "max" if accel=="tcg" else "qemu64,-svm,+ssse3,+sse4.1,+sse4.2,+popcnt,+cx16,+aes"
    args = [str(qemu), "-name", "XSX-VM  /  M16  /  Windows Server 2025",
            "-machine", "q35", "-accel", accel, "-cpu", cpu,
            "-smp", "8,sockets=1,cores=8,threads=1", "-m", "6144",
            "-nodefaults", "-nic", "none", "-display", "none" if opts.test else "sdl",
            "-device", "VGA", "-bios", firmware.name, "-rtc", "base=localtime",
            "-device", "qemu-xhci", "-device", "usb-tablet", "-qmp", "stdio",
            "-chardev", f"file,id=debug,path={debug.name}",
            "-device", "isa-debugcon,iobase=0x402,chardev=debug"]
    if opts.test:
        args += ["-drive", "if=none,id=system,file=../signed-esp.img,snapshot=on,format=raw"]
    else:
        args += ["-drive", "if=none,id=system,file=windows.qcow2,format=qcow2,discard=unmap"]
    args += ["-device","nvme,drive=system,serial=XSX16WINDOWS,bootindex=1"]
    (folder / (prefix+"-args.json")).write_text(json.dumps(args,indent=2))
    env = dict(os.environ, SDL_VIDEO_WINDOW_POS="35,50")
    with errors.open("wb") as err:
        return subprocess.Popen(args, cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=err, env=env)


class Monitor:
    def __init__(self, vm):
        self.vm = vm
        self.resets = 0
        self.last = "Firmware startup"
        self.start = time.monotonic()
        self.previous = (self.start,0,0)
        self.captured = 0
        self.boot = False
        self.kernel = ct.WinDLL("kernel32",use_last_error=True)
        self.kernel.OpenProcess.restype = ct.c_void_p
        self.handle = ct.c_void_p(self.kernel.OpenProcess(0x1000,False,vm.pid))
        self.cpu = self.cpu_time()

    def cpu_time(self):
        t = (ct.c_ulonglong*4)()
        if self.handle and self.kernel.GetProcessTimes(self.handle,*[ct.byref(t,i*8) for i in range(4)]):
            return (t[2]+t[3])/10000000
        return None

    def receive(self):
        line = self.vm.stdout.readline()
        if not line:
            raise EOFError(errors.read_text(errors="replace")[-400:])
        return json.loads(line)

    def call(self, name, **kwargs):
        self.vm.stdin.write((json.dumps(dict(execute=name,arguments=kwargs))+"\n").encode())
        self.vm.stdin.flush()
        while True:
            data = self.receive()
            if "event" in data:
                if data["event"]=="RESET":
                    self.resets += 1
                    self.last = "Guest reset"
                continue
            if "error" in data:
                raise RuntimeError(str(data["error"]))
            return data["return"]

    def sample(self):
        state = self.call("query-status")["status"]
        drives = self.call("query-blockstats")
        stats = next(b["stats"] for b in drives if b.get("device")=="system")
        read, write = stats["rd_bytes"],stats["wr_bytes"]
        now = time.monotonic()
        prev,oldrd,oldwr = self.previous
        dt = max(.001,now-prev)
        self.previous = now,read,write
        cpu = self.cpu_time()
        load = None if cpu is None or self.cpu is None else round((cpu-self.cpu)/dt,2)
        self.cpu = cpu
        if not self.boot:
            trace = debug.read_bytes().lower()
            if b"bootmgfw.efi" in trace or b"bootx64.efi" in trace:
                self.last = "EFI boot file located"
            if b"mpinitchangeaploopcallback() done" in trace:
                self.last = "UEFI boot services exited"
                self.boot = True
        elapsed = int(now-self.start)
        if opts.observe and elapsed>=self.captured+5 and elapsed<=180 and not (folder/"end-capture").exists():
            self.call("screendump",filename="boot-screen.png",format="png")
            self.captured = elapsed
        if getattr(events,"send_cad",False):
            events.send_cad=False
            self.call("send-key",keys=[
                {"type":"qcode","data":"ctrl"},
                {"type":"qcode","data":"alt"},
                {"type":"qcode","data":"delete"},
            ])
        return dict(state=state,seconds=elapsed,cpus=self.cpus,ram=self.ram,capacity=self.capacity,
                    read=read,write=write,read_rate=(read-oldrd)/dt,write_rate=(write-oldwr)/dt,
                    host_cores=load,resets=self.resets,firmware=self.last,accelerator=accel)

    def run(self):
        try:
            if "QMP" not in self.receive():
                raise RuntimeError("Missing QMP greeting")
            self.call("qmp_capabilities")
            self.cpus = len(self.call("query-cpus-fast"))
            self.ram = self.call("query-memory-size-summary")["base-memory"]
            blocks = self.call("query-block")
            if len(blocks)!=1:
                raise RuntimeError("Expected one disk")
            self.capacity = blocks[0]["inserted"]["image"]["virtual-size"]
            with telemetry.open("w",encoding="utf8") as data:
                while self.vm.poll() is None:
                    result = self.sample()
                    print(json.dumps(result),file=data,flush=True)
                    events.put(result)
                    if opts.test and result["seconds"]>=7:
                        self.call("quit")
                        break
                    time.sleep(1)
        except (EOFError,BrokenPipeError) as e:
            if self.vm.wait(timeout=10):
                events.put(str(e))
        except Exception as e:
            events.put(str(e))
            if opts.test and self.vm.poll() is None:
                self.vm.terminate()
        finally:
            if self.handle:
                self.kernel.CloseHandle(self.handle)


if __name__ == "__main__":
    if opts.test:
        vm=launch()
        Monitor(vm).run()
        vm.wait(timeout=15)
        result=list(events.queue)[-1]
        print(result)
        if not isinstance(result,dict) or result["cpus"]!=8 or result["read"]==0:
            raise SystemExit(1)
    else:
        from panel import show
        show(launch,Monitor,events)

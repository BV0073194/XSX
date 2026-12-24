"""Display WHP guest memory and counters. The recovery probe runs separately."""
import mmap
import os
import queue

import subprocess as sp
import threading
import tkinter as tk
from pathlib import Path
from PIL import Image, ImageTk

root_path = Path(__file__).resolve().parents[1]
os.chdir(root_path)
out = Path("build/m22")
root = tk.Tk()
root.title("XSX | Milestone 22 | Native WHP")
bg = "#101820"
root.configure(bg=bg)
def label(parent, text="", color="#dce5f1", size=11):
    return tk.Label(parent, text=text, fg=color, bg=bg, justify="left",
                    anchor="w", font=("Segoe UI", size))

label(root, "XSX   /   22      •      Native WHP     /     UEFI     /     Windows PE", "#66ebbc", 16).pack(anchor="w", padx=20, pady=14)
screen = tk.Label(root, bg="black", bd=0)
screen.pack(side="left", padx=16, pady=(0,16))
panel = tk.Frame(root, bg=bg, width=310, height=540)
panel.pack(side="left", fill="y")
panel.pack_propagate(False)
label(panel, "GUEST HARDWARE", "#72d8ff").pack(anchor="w")
stats = label(panel, "Starting partition…")
stats.pack(anchor="w", pady=12)
label(panel, "FIRMWARE TRACE", "#72d8ff").pack(anchor="w")
boot = label(panel, "Waiting for serial output")
boot.pack(anchor="w", pady=10)
label(panel, "SEPARATE XBOX PROBE", "#72d8ff").pack(anchor="w")
probe = label(panel, "Checking recovery media…", "#ffcd87")
probe.pack(anchor="w", pady=10)
status = label(panel, "View only   •   Close to stop VM", "#93a5b7")
status.pack(anchor="w", pady=10)
events = queue.Queue()
flags = sp.CREATE_NO_WINDOW
cache = root_path / "build/CMakeCache.txt"
staged = cache.is_file() and "XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace")
candidate = root_path / "build/candidate/Release/xsx.exe"
release = root_path / "build/Release/xsx.exe"
xsx = (candidate if staged and candidate.is_file() else release if release.is_file()
       else candidate if candidate.is_file() else release)
if not xsx.is_file() or not (root_path / "build/Release/xsx_uefi.exe").is_file():
    raise SystemExit("Build the xsx targets first")
vm = sp.Popen([str(root_path / "build/Release/xsx_uefi.exe"),"3600"],stdout=sp.PIPE, stderr=sp.STDOUT, creationflags=flags)
xbox = sp.Popen([str(xsx),"xbox-boot","build/recovery.ntfs"],stdout=sp.PIPE, stderr=sp.STDOUT, creationflags=flags)
def collect(proc, name):
    with (out/name).open("wb") as f:
        for raw in proc.stdout:
            f.write(raw)
            f.flush()
            events.put(raw.decode(errors="replace").strip())
    events.put(f"{name} exit {proc.wait()}")
for proc, name in [(vm,"native.log"), (xbox,"recovery.log")]:
    threading.Thread(target=collect,args=(proc,name),daemon=True).start()

view = None
width = height = 0
summary = ""
def update():
    global view, width, height, summary
    while not events.empty():
        line = events.get()
        if "BdsDxe: starting Boot" in line:
            boot.config(text="OVMF started EFI boot option")
        if "BlInitializeLibrary failed" in line or line.startswith(("Failure","GPA","Timeout")):
            boot.config(text=line)
        if line.startswith("[WAIT] Publisher"):
            probe.config(text="Publisher trust unavailable\nXbox OS execution blocked")
        if line.startswith("recovery.log exit") and "Checking" in probe.cget("text"):
            probe.config(text=line)
        if line.startswith("native.log exit"):
            status.config(text=line,fg="#ffcd87")
        if line[:1].isdigit() and " ms  CS:RIP " in line:
            fields = line.split()
            summary = (f"1 vCPU   /   1536 MiB   /   xAPIC\n"
                       f"Uptime     {int(fields[0])/1000:.1f} s\n"
                       f"VP exits    {int(fields[7]):,}\n"
                       f"RIP           {fields[3].split(':')[1]}\n"
                       f"I/O port    0x{fields[9]}\n"
                       f"VirtIO       {fields[-1]} reads   /   RO")
        if line.startswith("VGA "):
            width,height = map(int,line.split()[2].split("x"))
        if line.startswith("IRQ "):
            stats.config(text=summary+f"\nHPET       {line.split()[1]} IRQs\nGOP         {width} × {height}")
    if 0<width<=4096 and 0<height<=4096 and width*height<=4194304:
        if view is None and vm.poll() is None:
            view=mmap.mmap(-1,16<<20,tagname=r"Local\XSX_M22_FRAME",access=mmap.ACCESS_READ)
        if view:
            img=Image.frombytes("RGB",(width,height),view[:width*height*4],"raw","BGRX")
            photo=ImageTk.PhotoImage(img.resize((896,560)))
            screen.configure(image=photo)
            screen.image=photo
    root.after(100,update)

def close():
    for proc in (vm,xbox):
        if proc.poll() is None:
            proc.terminate()
    root.destroy()
root.protocol("WM_DELETE_WINDOW",close)
update()
root.mainloop()

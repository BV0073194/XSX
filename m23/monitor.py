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
out = Path("build/m23")
root = tk.Tk()
root.title("XSX | Milestone 23 | Native WHP")
bg = "#101820"
root.configure(bg=bg)
def label(parent, text="", color="#dce5f1", size=11):
    return tk.Label(parent, text=text, fg=color, bg=bg, justify="left",
                    anchor="w", font=("Segoe UI", size))

label(root, "XSX   /   23      •      Native WHP     /     UEFI     /     Windows PE", "#66ebbc", 16).pack(anchor="w", padx=20, pady=14)
screen = tk.Label(root, bg="black", bd=0)
screen.pack(side="left", padx=16, pady=(0,16))
panel = tk.Frame(root, bg=bg, width=310, height=540)
panel.pack(side="left", fill="y")
panel.pack_propagate(False)
label(panel, "GUEST HARDWARE", "#72d8ff").pack(anchor="w")
stats = label(panel, "Starting partition…")
stats.pack(anchor="w", pady=6)
label(panel, "FIRMWARE TRACE", "#72d8ff").pack(anchor="w")
boot = label(panel, "Waiting for serial output")
boot.pack(anchor="w", pady=5)
label(panel, "SEPARATE XBOX PROBE", "#72d8ff").pack(anchor="w")
probe = label(panel, "Checking recovery media…", "#ffcd87")
probe.pack(anchor="w", pady=5)
status = label(panel, "Click guest to type. Save with\nwpeutil shutdown", "#93a5b7")
status.pack(anchor="w", pady=5)
events = queue.Queue()
flags = sp.CREATE_NO_WINDOW
cache = root_path / "build/CMakeCache.txt"
staged = cache.is_file() and "XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace")
candidate = root_path / "build/candidate/Release/xsx.exe"
release = root_path / "build/Release/xsx.exe"
xsx = (candidate if staged and candidate.is_file() else release if release.is_file()
       else candidate if candidate.is_file() else release)
if not xsx.is_file() or not (root_path / "build/Release/xsx23.exe").is_file():
    raise SystemExit("Build the xsx targets first")
vm = sp.Popen([str(root_path / "build/Release/xsx23.exe"),"0"],stdin=sp.PIPE,stdout=sp.PIPE, stderr=sp.STDOUT, creationflags=flags)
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
storage = cores = ""
def update():
    global view, width, height, summary, storage, cores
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
            status.config(text="VM stopped" if line.endswith("exit 0") else line,fg="#ffcd87")
        if line[:1].isdigit() and " ms  CS:RIP " in line:
            fields = line.split()
            summary = (f"8 vCPUs   /   1536 MiB   /   xAPIC\n"
                       f"Uptime     {int(fields[0])/1000:.1f} s\n"
                       f"VP exits    {int(fields[7]):,}\n"
                       f"RIP           {fields[3].split(':')[1]}\n"
                       f"I/O port    0x{fields[9]}\n"
                       f"VirtIO       {fields[-1]} reads   /   RO")
        if line.startswith("VGA "):
            width,height = map(int,line.split()[2].split("x"))
        if line.startswith("CPU "):
            mask=int(line.split()[1],16)
            cores="Kernel entry    "+ " ".join(str(i) if mask>>i&1 else "–" for i in range(8))
        if line.startswith("SATA "):
            _,bar,r,w,x,msi,vec=line.split()
            storage=f"SSD     {r} reads   /   {w} writes\nXbox    {x} reads   /   overlay"
        if line.startswith("IRQ "):
            stats.config(text=summary+f"\nHPET       {line.split()[1]} IRQs\nGOP         {width} × {height}\n{cores}\n{storage}")
    if 0<width<=4096 and 0<height<=4096 and width*height<=4194304:
        if view is None and vm.poll() is None:
            view=mmap.mmap(-1,16<<20,tagname=r"Local\XSX_M23_FRAME",access=mmap.ACCESS_READ)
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
import ctypes
import sys
def send(*packet):
    if vm.poll() is None:
        try:
            vm.stdin.write(bytes(packet))
            vm.stdin.flush()
        except BrokenPipeError:
            pass

def key(code,up=False):
    if code:
        send(1,int(code>255),(code&127)|(128 if up else 0),0)
def keyboard(e,up):
    key(ctypes.windll.user32.MapVirtualKeyW(e.keycode,4),up)
root.bind("<KeyPress>",lambda e:keyboard(e,False))
root.bind("<KeyRelease>",lambda e:keyboard(e,True))
last=None
buttons=0
def mouse(e,change=0):
    global buttons,last
    if change:
        screen.focus_set()
        buttons=buttons|change if change>0 else buttons&~(-change)
    x,y=e.x,e.y
    dx,dy=(0,0) if not last else (x-last[0],last[1]-y)
    last=x,y
    dx,dy=[max(-127,min(127,v)) for v in (dx,dy)]
    send(2,8|buttons|(16 if dx<0 else 0)|(32 if dy<0 else 0),dx&255,dy&255)
screen.bind("<Motion>",mouse)
for button,bit in [(1,1),(3,2)]:
    screen.bind(f"<ButtonPress-{button}>",lambda e,b=bit:mouse(e,b))
    screen.bind(f"<ButtonRelease-{button}>",lambda e,b=bit:mouse(e,-b))

def diagnostics():
    # Send only to the VM pipe. Leave the host keyboard and clipboard alone.
    text="echo %number_of_processors% processors & vol c: & vol d:\rdir /b d:\\$SystemUpdate\\*.xvd | find /c /v \"\"\r"
    if "--read-test" in sys.argv:
        text += "type c:\\m23-test.txt\r"
    def type_next():
        nonlocal text
        if not text:
            return
        ch,text=text[0],text[1:]
        vk=ctypes.windll.user32.VkKeyScanW(ord(ch))
        code=ctypes.windll.user32.MapVirtualKeyW(vk&255,0)
        if vk&256:key(42)
        key(code)
        key(code,True)
        if vk&256:key(42,True)
        root.after(25,type_next)
    type_next()
tk.Button(panel,text="Type drive check in guest",command=diagnostics,takefocus=False).pack(anchor="w")
if "--check" in sys.argv:
    root.after(21000,diagnostics)
root.protocol("WM_DELETE_WINDOW",close)
update()
root.mainloop()

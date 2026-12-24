"""Live Milestone 19 WHP frames and measured execution events."""
from pathlib import Path
from queue import Queue, Empty
import sys
import subprocess
import threading
import time
import tkinter as tk

root = Path(__file__).resolve().parents[1]
chain = "--chain" in sys.argv
number = 20 if chain else 19
out = root / f"build/m{number}"
out.mkdir(parents=True, exist_ok=True)
# Follow CMake's active build mode, falling back to Release before publish.
cache = root / "build/CMakeCache.txt"
staged = ("XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace").splitlines()
          if cache.is_file() else False)
candidate = root / "build/candidate/Release/xsx.exe"
release = root / "build/Release/xsx.exe"
exe = (candidate if staged and candidate.is_file() else release if release.is_file()
       else candidate if candidate.is_file() else release)
bg, card, ink, dim = "#09111b", "#122132", "#f0f6ff", "#a1bbd1"
green, blue, gold, red = "#50e7bb", "#82c6ff", "#ffc879", "#ff8e89"
win = tk.Tk()
win.title(f"XSX-VM    /    {number}    /    Execution monitor")
win.configure(bg=bg, padx=22, pady=16)
win.resizable(False, False)
events = Queue(maxsize=16)
child = frame = last = None
action = None
entries = set()
second = set()
fields = {}


def label(parent, text, size=11, color=ink, face="Segoe UI", bold=False):
    return tk.Label(parent, text=text, font=(face, size, "bold" if bold else "normal"),
                    anchor="w", bg=parent["bg"], fg=color, bd=0)


def line(box, key, size=11, color=ink, mono=False):
    item = label(box, "—", size, color, "Consolas" if mono else "Segoe UI")
    item.pack(fill="x", pady=2)
    fields[key] = item


def setval(key, value, color=ink):
    fields[key].config(text=value, fg=color)


def panel(parent, title):
    box = tk.Frame(parent, bg=card, padx=15, pady=12)
    box.pack(fill="both", expand=True, pady=(0, 12))
    label(box, title, 10, dim, bold=True).pack(fill="x", pady=(0, 8))
    return box


head = tk.Frame(win, bg=bg)
head.pack(fill="x", pady=(0, 13))
label(head, f"XSX-VM    /    {number}", 11, green, bold=True).pack(side="left", padx=(0, 20))
label(head, "Authenticated handoff" if chain else "Platform & execution", 19, bold=True).pack(side="left")
status = label(head, "STARTING", 11, gold, bold=True)
status.pack(side="right")
body = tk.Frame(win, bg=bg)
body.pack()
left = tk.Frame(body, bg=bg)
left.pack(side="left", fill="y")
right = tk.Frame(body, bg=bg, width=445 if chain else 405)
right.pack(side="left", fill="y", padx=(12, 0))
right.pack_propagate(False)
guest = panel(left, "01    /    SECOND STAGE     ·     RESEARCH OS     /     1280 × 720" if chain else "01    /    RESEARCH KERNEL      ·      1280 × 720 GUEST FRAMEBUFFER")
screen = tk.Canvas(guest, width=640, height=360, bg=bg, highlightthickness=0)
screen.pack()
line(guest, "clock", 10)
trace = panel(left, "02    /    WHP EXECUTION TRACE      ·      ROTATING VP SAMPLE")
for key in ("rip", "regs", "irq"):
    line(trace, key, 11, mono=True)
auth = panel(right, "03    /    SIGNED BOOT CHAIN" if chain else "03    /    LAB AUTHENTICATION")
line(auth, "auth", 13)
line(auth, "entry")
line(auth, "hash", 10, mono=True)
if chain:
    line(auth, "stage2", 13)
    line(auth, "entry2")
    line(auth, "hash2", 10, mono=True)
else:
    line(auth, "fault", 10)
platform = panel(right, "04    /    VIRTUAL HARDWARE")
for key in ("ram", "acpi", "disk", "io"):
    line(platform, key)
rec = panel(right, "05    /    XBOX RECOVERY      ·      READ ONLY")
line(rec, "trees", 13)
for key in ("updater.xvd", "ScarlettHost.xvd", "system.xvd"):
    line(rec, key, 10, mono=True)
line(rec, "decision", 11)
line(rec, "execution", 10)
foot = tk.Frame(win, bg=bg)
foot.pack(fill="x")
message = label(foot, "Waiting for WHP…", 10, dim)
message.pack(side="left")
buttons = []


def request(which):
    global action
    if child is None:
        if which == "close":
            win.destroy()
        elif which == "restart":
            launch()
        return
    action = which
    status.config(text="STOPPING", fg=gold)
    for button in buttons:
        button.config(state="disabled")
    try:
        child.stdin.write(b"q")
        child.stdin.flush()
    except OSError:
        pass


for title, which in (("Shut down", "stop"), ("Restart", "restart")):
    b = tk.Button(foot, text=title, command=lambda w=which: request(w), bg=card, fg=ink,
                  activebackground=green, activeforeground=bg, relief="flat", cursor="hand2",
                  font=("Segoe UI", 10, "bold"), padx=17, pady=5)
    b.pack(side="right", padx=(10, 0))
    buttons.append(b)


def consume(proc):
    try:
        with (out / "execution.log").open("a", encoding="utf8") as log:
            log.write(time.strftime("\n%Y-%m-%d %H:%M:%S\n"))
            for raw in iter(proc.stdout.readline, b""):
                text = raw.decode(errors="replace").strip()
                if text.startswith("FRAME "):
                    rgb = proc.stdout.read(1280 * 720 * 3)
                    if len(rgb) != 1280 * 720 * 3:
                        break
                    events.put((text, rgb))
                else:
                    events.put((text, None))
                if not text.startswith(("TRACE ", "FRAME ")) or int(text.split()[1]) % 50 == 0:
                    log.write(text + "\n")
                    log.flush()
    finally:
        proc.stdout.close()
        events.put((proc.wait(), None))


def launch():
    global child, action, last
    action = last = None
    screen.delete("all")
    entries.clear()
    second.clear()
    for key in fields:
        setval(key, "—", dim)
    for button in buttons:
        button.config(state="normal")
    status.config(text="STARTING", fg=gold)
    message.config(text="Opening signed system volume…", fg=dim)
    try:
        child = subprocess.Popen([str(exe), f"m{number}-stream"], cwd=root, stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 creationflags=subprocess.CREATE_NO_WINDOW)
    except OSError as error:
        message.config(text=str(error)[:90], fg=red)
        status.config(text="FAILED", fg=red)
        return
    threading.Thread(target=consume, args=(child,), daemon=True).start()


def render(text, rgb):
    global frame, last
    parts = text.split()
    if not parts:
        return
    name, *v = parts
    if name == "AUTH":
        setval("auth", "Ed25519 chain verified", green)
    elif name == "ROOT":
        setval("auth", f"1   Kernel   ·   Ed25519   {v[0][:10]}", green)
    elif name == "SECOND":
        setval("stage2", f"2   Research OS   ·   Ed25519   {v[1][:10]}", green)
        setval("hash2", "SHA-256  " + v[0][:28] + "…", dim)
    elif name == "ENTER2":
        second.add(v[0])
        setval("entry2", f"{len(second)}/8 entered   ·   RX  0x{v[1]} – 0x{int(v[1],16)+4095:x}", blue)
    elif name == "OFFLINE":
        setval("trees", "Recovery drive detached", gold)
        setval("execution", "Research boot only", dim)
    elif name == "FAULT" and not chain:
        setval("fault", "2 expected write faults   /   RX and RO", blue)
    elif name == "IMAGE":
        setval("hash", "SSD SHA-256  " + v[0][:24] + "…", dim)
        setval("ram", f"{int(v[1])//2**20} MiB    ·    RX  0x{v[2]} – 0x{int(v[3],16)-1:x}")
    elif name == "ENTRY":
        entries.add(v[0])
        setval("entry", f"{len(entries)}/8 entered  ·  0x{v[1]} → 0x{v[2]}", blue)
    elif name == "BUS":
        setval("acpi", f"ACPI   /   MADT 0x{v[2]}   /   xAPIC")
        unit = "interrupt completions" if chain else "reads completed"
        setval("io", f"Lab NVMe queue    ·    {v[0]} {unit}")
    elif name == "BOOT":
        media = f"{int(v[1])//2**30} GiB NTFS" if int(v[1]) else "SSD only"
        setval("disk", f"GPT SSD    /    Boot #{v[0]}    /    {media}")
    elif name == "TRACE":
        n, cpu, stub, rip, rsp, rax, cr3, timer, ipi = v
        stage = "stage 2" if chain else "research .text"
        setval("rip", f"VP {cpu}    RET 0x{stub}  →  RIP 0x{rip}    /    {stage}", green)
        setval("regs", f"RSP 0x{rsp}     RAX 0x{rax}     CR3 0x{cr3}", blue)
        setval("irq", f"Timer {int(timer):,}      IPIs {int(ipi):,}      Round {int(n):,}")
    elif name == "XVD":
        file, pages, digest, match = v
        setval(file, f"{file:<18}{int(pages):>8,}  " + ("PIN OK" if match == "1" else "MISMATCH"),
               green if match == "1" else red)
    elif name == "DECISION":
        setval("decision", "Publisher trust unprovisioned" if v[0] == "10" else "Recovery check failed",
               gold if v[0] == "10" else red)
        setval("execution", "Xbox OS withheld    /    No Xbox entry", dim)
    elif name == "FRAME":
        n, total, matched, unsupported, failed, done = map(int, v)
        last = time.monotonic()
        frame = tk.PhotoImage(data=b"P6\n1280 720\n255\n" + rgb, format="PPM").subsample(2)
        screen.delete("all")
        screen.create_image(0, 0, image=frame, anchor="nw")
        if total or done:
            setval("trees", f"{matched} / {total} XVD trees matched",
               red if failed else green if done and matched == total else gold)
        setval("clock", f"8 synchronized processors     •     Frame {n:,}     •     50% view", dim)
        if not action:
            status.config(text="●  LIVE", fg=green)
            message.config(text="Single-step trace at guest return    /    Full digests in execution.log", fg=dim)
    elif name == "Failure":
        message.config(text=text, fg=red)


def poll():
    global child
    for _ in range(12):
        try:
            text, data = events.get_nowait()
        except Empty:
            break
        if isinstance(text, int):
            child.stdin.close()
            child = None
            if action == "close":
                win.destroy()
                return
            if action == "restart":
                launch()
            else:
                status.config(text=f"EXIT {text}" if text else "OFFLINE", fg=red if text else gold)
                buttons[0].config(state="disabled")
                buttons[1].config(state="normal")
                if text:
                    message.config(text=f"Boot stopped. See build/m{number}/execution.log", fg=red)
        else:
            render(text, data)
    if child and not action and last and time.monotonic() - last > 2:
        status.config(text="NO FRAMES", fg=gold)
    win.after(30, poll)


win.protocol("WM_DELETE_WINDOW", lambda: request("close"))
launch()
poll()
win.mainloop()

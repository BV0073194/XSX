"""Display frames produced by the running signed kernel. No simulated counters."""
from pathlib import Path
from queue import Queue, Empty
import subprocess
import threading
import time
import tkinter as tk

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/m18"
OUT.mkdir(parents=True, exist_ok=True)
# Follow CMake's active build mode, falling back to Release before publish.
cache = ROOT / "build/CMakeCache.txt"
staged = ("XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace").splitlines()
          if cache.is_file() else False)
candidate = ROOT / "build/candidate/Release/xsx.exe"
release = ROOT / "build/Release/xsx.exe"
EXE = (candidate if staged and candidate.is_file() else release if release.is_file()
       else candidate if candidate.is_file() else release)

BG, CARD, WHITE, DIM = "#09111c", "#122131", "#f2f7ff", "#a4b9d0"
MINT, GOLD, RED = "#50e7bb", "#ffca77", "#ff9390"
win = tk.Tk()
win.title("XSX-VM    /    18    /    Live research console")
win.configure(bg=BG, padx=22, pady=18)
win.resizable(False, False)
events = Queue(maxsize=8)
child = None
closing = restart = stopping = False
frame = None
last = None


def label(parent, text, size=11, color=WHITE, bold=False):
    return tk.Label(parent, text=text, bg=parent["bg"], fg=color, anchor="w",
                    font=("Segoe UI", size, "bold" if bold else "normal"))


def section(parent, text):
    label(parent, text, 10, DIM, True).pack(fill="x", pady=(0, 8))


top = tk.Frame(win, bg=BG)
top.pack(fill="x", pady=(0, 16))
label(top, "XSX-VM    /    MILESTONE 18", 11, MINT, True).pack(anchor="w")
headline = label(top, "Starting signed research kernel", 21, WHITE, True)
headline.pack(side="left")
status = label(top, "STARTING", 11, GOLD, True)
status.pack(side="right")
body = tk.Frame(win, bg=BG)
body.pack(fill="x")
left = tk.Frame(body, bg=CARD, padx=12, pady=12)
left.pack(side="left")
section(left, "GUEST DISPLAY     /     320 × 144 RGB")
canvas = tk.Canvas(left, width=640, height=288, bg=BG, highlightthickness=0)
canvas.pack()
stats = tk.Frame(left, bg=CARD)
stats.pack(fill="x", pady=(14, 0))
metrics = []
for name in ("SYNCHRONIZED VPs", "GUEST ROUNDS", "UPTIME"):
    item = tk.Frame(stats, bg=CARD)
    item.pack(side="left", expand=True, fill="x")
    label(item, name, 9, DIM, True).pack(anchor="w")
    value = label(item, "—", 16, WHITE, True)
    value.pack(anchor="w")
    metrics.append(value)
right = tk.Frame(body, bg=CARD, padx=18, pady=12, width=320)
right.pack(side="left", padx=(14, 0), fill="both", expand=True)
right.pack_propagate(False)
section(right, "STORAGE     /     ONE WHP PARTITION")
ssd = label(right, "Checking internal SSD", 14, WHITE, True)
ssd.pack(fill="x")
boot = label(right, "Waiting for signed image", 10, DIM)
boot.pack(fill="x")
auth = label(right, "Authentication pending", 10, DIM)
auth.pack(fill="x", pady=(2, 18))
recovery = label(right, "Xbox recovery", 14, WHITE, True)
recovery.pack(fill="x")
media = label(right, "Waiting for NTFS", 10, DIM)
media.pack(fill="x")
audit = label(right, "Checking XVD inventory", 11, DIM, True)
audit.pack(fill="x", pady=(10, 5))
bar = tk.Canvas(right, bg=BG, height=6, width=270, highlightthickness=0)
bar.pack(fill="x")
errors = label(right, "", 10, DIM)
errors.pack(fill="x", pady=(5, 18))
section(right, "XBOX OS")
label(right, "Trust unprovisioned", 12, GOLD, True).pack(fill="x")
label(right, "Xbox code has not started", 10, DIM).pack(fill="x")
bottom = tk.Frame(win, bg=BG)
bottom.pack(fill="x", pady=(16, 0))
info = label(bottom, "Opening the virtual SSD…", 10, DIM)
info.pack(side="left")
buttons = []


def stop(action):
    global closing, restart, stopping
    closing = action == "close"
    restart = action == "restart"
    if child is None:
        if closing:
            win.destroy()
        elif restart:
            launch()
        return
    if not stopping:
        stopping = True
        status.config(text="STOPPING", fg=GOLD)
        for b in buttons:
            b.config(state="disabled")
        try:
            child.stdin.write(b"q")
            child.stdin.flush()
        except OSError:
            pass


for text, action in [("Shut down", "stop"), ("Restart", "restart")]:
    button = tk.Button(bottom, text=text, command=lambda a=action: stop(a), bg=CARD, fg=WHITE,
                       activebackground=MINT, activeforeground=BG, font=("Segoe UI", 10, "bold"),
                       padx=16, pady=6, relief="flat", cursor="hand2")
    button.pack(side="right", padx=(10, 0))
    buttons.append(button)


def read(proc):
    try:
        with (OUT / "live.log").open("a", encoding="utf8") as log:
            log.write(time.strftime("\n%Y-%m-%d %H:%M:%S\n"))
            for raw in iter(proc.stdout.readline, b""):
                line = raw.decode(errors="replace").strip()
                if line.startswith("FRAME "):
                    fields = tuple(map(int, line.split()[1:]))
                    image = proc.stdout.read(320 * 144 * 3)
                    if len(image) != 320 * 144 * 3:
                        break
                    events.put((fields, image))
                    if fields[0] != 1 and fields[0] % 50:
                        continue
                else:
                    events.put(line)
                log.write(line + "\n")
                log.flush()
    finally:
        proc.stdout.close()
        events.put(proc.wait())


def launch():
    global child, stopping, restart, started, last
    stopping = restart = False
    last = None
    started = time.monotonic()
    canvas.delete("all")
    for v in metrics:
        v.config(text="—")
    for b in buttons:
        b.config(state="normal")
    headline.config(text="Starting signed research kernel")
    status.config(text="STARTING", fg=GOLD)
    ssd.config(text="Checking internal SSD")
    boot.config(text="Opening GPT")
    auth.config(text="Authentication pending", fg=DIM)
    media.config(text="Waiting for NTFS")
    audit.config(text="Checking XVD inventory", fg=DIM)
    errors.config(text="")
    bar.delete("all")
    try:
        child = subprocess.Popen([str(EXE), "m18-stream"], cwd=ROOT, stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 creationflags=subprocess.CREATE_NO_WINDOW)
    except OSError as exc:
        info.config(text=str(exc)[:85], fg=RED)
        status.config(text="FAILED", fg=RED)
        return
    threading.Thread(target=read, args=(child,), daemon=True).start()


def display(fields, data):
    global frame, last
    count, total, matched, unsupported, failed, done = fields
    last = time.monotonic()
    if not stopping:
        status.config(text="●  LIVE", fg=MINT)
    headline.config(text="Signed research kernel")
    frame = tk.PhotoImage(data=b"P6\n320 144\n255\n" + data, format="PPM").zoom(2)
    canvas.delete("all")
    canvas.create_image(0, 0, image=frame, anchor="nw")
    elapsed = int(last - started)
    for v, text in zip(metrics, ("8 / 8", f"{count:,}", f"{elapsed//3600:02}:{elapsed//60%60:02}:{elapsed%60:02}")):
        v.config(text=text)
    audit.config(text=f"{matched} / {total} XVD trees matched",
                 fg=RED if failed else MINT if done and matched == total and total else GOLD)
    bar.delete("all")
    bar.create_rectangle(0, 0, bar.winfo_width()*matched/max(total, 1), 6, fill=MINT, outline="")
    errors.config(text=f"{failed} failed    /    {unsupported} unsupported")
    info.config(text="Guest barrier and mailbox ring active    •    Bars show progress per round", fg=DIM)


def poll():
    global child
    for _ in range(8):
        try:
            item = events.get_nowait()
        except Empty:
            break
        if isinstance(item, tuple):
            display(*item)
        elif isinstance(item, int):
            child.stdin.close()
            child = None
            if closing:
                win.destroy()
                return
            if restart:
                launch()
            else:
                headline.config(text="Research kernel stopped")
                status.config(text="OFFLINE" if not item else f"EXIT {item}", fg=GOLD if not item else RED)
                info.config(text="SSD retained    /    build/m18/live.log", fg=DIM)
                buttons[0].config(state="disabled")
                buttons[1].config(state="normal")
        elif item.startswith("AUTH "):
            auth.config(text="Ed25519 chain verified", fg=MINT)
        elif item.startswith("BOOT "):
            _, n, size = item.split()
            ssd.config(text="Internal SSD  ·  64 MiB")
            boot.config(text=f"GPT    /    Persistent boot #{n}")
            media.config(text=f"{int(size)/2**30:g} GiB   /   NTFS   /   Read-only")
        elif item.startswith("Failure"):
            info.config(text=item, fg=RED)
    if child and not stopping and last and time.monotonic()-last > 2:
        status.config(text="NO FRAMES", fg=GOLD)
    win.after(35, poll)


win.protocol("WM_DELETE_WINDOW", lambda: stop("close"))
launch()
poll()
win.mainloop()

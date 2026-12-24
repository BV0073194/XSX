"""Live WHP boot monitor. All state transitions come from the child process."""
from pathlib import Path
import queue
import re
import subprocess
import threading
import tkinter as tk
from tkinter.scrolledtext import ScrolledText

root = Path(__file__).resolve().parents[1]
out = root / "build/m17"
out.mkdir(exist_ok=True, parents=True)
# Follow CMake's active build mode, falling back to Release before publish.
cache = root / "build/CMakeCache.txt"
staged = ("XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace").splitlines()
          if cache.is_file() else False)
candidate = root / "build/candidate/Release/xsx.exe"
release = root / "build/Release/xsx.exe"
exe = (candidate if staged and candidate.is_file() else release if release.is_file()
       else candidate if candidate.is_file() else release)

events = queue.Queue()
bg, panel, ink, muted = "#0b121c", "#142131", "#edf5ff", "#9ab1c8"
green, amber, red = "#50e6bb", "#ffca76", "#ff8d89"
win = tk.Tk()
win.title("XSX-VM    /    17    /    Authenticated boot monitor")
win.configure(bg=bg, padx=24, pady=18)
win.columnconfigure(0, weight=1)
win.rowconfigure(3, weight=1)


def label(parent, text, size=11, color=ink, bold=False):
    return tk.Label(parent, text=text, fg=color, bg=parent["bg"], anchor="w",
                    font=("Segoe UI", size, "bold" if bold else "normal"))


label(win, "XSX-VM    /    MILESTONE 17                                      WHP    ·    x86-64",
      10, green, True).grid(row=0, sticky="ew")
title = label(win, "Starting the research kernel", 21, ink, True)
title.grid(row=1, sticky="ew", pady=(3, 16))
body = tk.Frame(win, bg=bg)
body.grid(row=2, sticky="ew")
body.columnconfigure(1, weight=1)
left = tk.Frame(body, bg=panel, padx=12, pady=10)
left.grid(row=0, column=0, sticky="nsew")
label(left, "01    /    GUEST FRAMEBUFFER     ·     320 × 144 RGB", 10, muted, True).pack(fill="x", pady=(0, 8))
canvas = tk.Canvas(left, width=640, height=288, bg=bg, highlightthickness=0)
canvas.pack()
right = tk.Frame(body, bg=panel, padx=18, pady=10)
right.grid(row=0, column=1, sticky="nsew", padx=(14, 0))
label(right, "02    /    XBOX RECOVERY", 10, muted, True).pack(fill="x")
files = {}
for name in ("updater.xvd", "ScarlettHost.xvd", "system.xvd"):
    label(right, name, 12, ink, True).pack(fill="x", pady=(10, 0))
    files[name] = label(right, "Waiting for media", 10, muted)
    files[name].pack(fill="x")
trust = label(right, "Trust check pending", 11, muted, True)
trust.pack(fill="x", pady=(14, 0))
state = label(right, "Xbox OS has not started", 10, muted)
state.pack(fill="x")
log = ScrolledText(win, bg=panel, fg=muted, font=("Consolas", 10), height=12,
                   width=112, relief="flat", padx=12, pady=10, wrap="word", state="disabled")
log.grid(row=3, sticky="nsew", pady=(14, 0))
for tag, color in (("PASS", green), ("WAIT", amber), ("FAIL", red), ("FRAME", green)):
    log.tag_configure(tag, foreground=color)
footer = label(win, "Running    /    build/m17/boot.log", 10, muted)
footer.grid(row=4, sticky="ew", pady=(8, 0))


def run():
    try:
        with (out / "boot.log").open("w", encoding="utf8") as f:
            with subprocess.Popen([str(exe), "m17"], cwd=root, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, errors="replace",
                                  creationflags=subprocess.CREATE_NO_WINDOW) as proc:
                for line in proc.stdout:
                    f.write(line)
                    f.flush()
                    events.put(line)
                code = proc.wait()
                f.write(f"Exit {code}\n")
                events.put(code)
    except OSError as error:
        events.put(f"[FAIL] {error}\n")
        events.put(-1)


current = None
frame = None
waiting = False


def refresh():
    global current, frame, waiting
    while not events.empty():
        line = events.get_nowait()
        if isinstance(line, int):
            if line == 10 and waiting and frame:
                title.config(text="Research kernel booted     /     Xbox OS waiting")
            else:
                title.config(text=f"Boot diagnostic stopped  ·  {line}", fg=red)
            footer.config(text=f"Exit {line}    /    build/m17/boot.log    /    Guest snapshot retained")
            return
        tag = line[1:].split("]", 1)[0] if line.startswith("[") else ""
        log.config(state="normal")
        log.insert("end", line, tag)
        log.see("end")
        log.config(state="disabled")
        if tag == "FRAME":
            frame = tk.PhotoImage(file=str(out / "guest.ppm")).zoom(2)
            canvas.create_image(0, 0, image=frame, anchor="nw")
            title.config(text="8 processors online     /     Checking recovery media")
        if "Guest loaded" in line:
            current = next((n for n in files if n in line), None)
        match = re.search(r"hash tree matched (\d+)", line)
        if match and current:
            files[current].config(text=f"{int(match[1]):,} pages  ·  tree matched", fg=green)
        if tag == "WAIT":
            waiting = True
            trust.config(text="Trust unprovisioned", fg=amber)
            state.config(text="Xbox OS execution withheld")
    win.after(40, refresh)


threading.Thread(target=run, daemon=True).start()
refresh()
win.mainloop()

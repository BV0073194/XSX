"""Desktop console for the two signed XSX research guests."""
import argparse
from datetime import datetime
import queue
import subprocess
import sys
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from PIL import Image, ImageDraw, ImageTk

from .vm_console import KEYS, ROOT, Session


PROFILES = {"m12": ("Recovery Lab", "8 processors", "8 GB · Read only"),
            "m11": ("Kernel Lab", "1 processor", "No recovery disk")}
INK, MUTED, BLUE = "#1c3045", "#516579", "#0069b5"
BAR, EDGE, SCREEN = "#f5f7fa", "#cbd3de", "#10151c"


def icon(name, color, size):
    """Small vector toolbar glyphs, rasterized at the display scale."""
    image = Image.new("RGBA", (96, 96))
    draw = ImageDraw.Draw(image)

    def line(*coords):
        draw.line(coords, color, 8, joint="curve")

    if name == "on":
        draw.polygon((22, 10, 87, 48, 22, 86), color)
    elif name == "off":
        draw.rounded_rectangle((15, 15, 81, 81), 6, color)
    elif name == "pause":
        for x in (19, 56):
            draw.rectangle((x, 14, x + 20, 82), color)
    elif name == "restart":
        draw.arc((12, 12, 84, 84), -55, 240, color, 9)
        draw.polygon((12, 9, 46, 9, 36, 39), color)
    elif name in ("fit", "full"):
        for x, dx in ((10, 24), (86, -24)):
            for y, dy in ((13, 21), (83, -21)):
                line(x + dx, y, x, y, x, y + dy)
        if name == "fit":
            draw.rectangle((26, 30, 70, 66), outline=color, width=7)
    elif name == "capture":
        draw.rounded_rectangle((6, 24, 90, 80), 8, outline=color, width=7)
        draw.ellipse((31, 35, 65, 69), outline=color, width=7)
        line(27, 24, 34, 13, 62, 13, 69, 24)
    elif name == "log":
        draw.rounded_rectangle((16, 7, 80, 88), 5, outline=color, width=7)
        for y in (29, 48, 67):
            line(29, y, 67, y)
    else:
        draw.rounded_rectangle((5, 10, 91, 68), 7, outline=color, width=8)
        line(48, 66, 48, 83)
        line(25, 83, 71, 83)
        if name == "active":
            draw.polygon((39, 23, 66, 39, 39, 55), "#18834a")
    return ImageTk.PhotoImage(image.resize((size, size), Image.Resampling.LANCZOS))


class Workstation:
    def __init__(self, root):
        self.root = root
        self.profile = "m12"
        self.session = self.frame = self.photo = self.resize_job = None
        self.state = "off"
        self.verified = self.failure = ""
        self.closing = self.restarting = self.full = False
        self.fit = tk.BooleanVar(value=True)
        self.images, self.buttons, self.entries = {}, {}, {}
        self.scale = max(1, root.winfo_fpixels("1i") / 96)
        root.option_add("*Font", ("Segoe UI", 10))
        root.configure(bg=EDGE)
        root.geometry(f"{min(self.px(1380), root.winfo_screenwidth()-48)}x"
                      f"{min(self.px(890), root.winfo_screenheight()-100)}")
        root.minsize(self.px(900), self.px(560))
        root.protocol("WM_DELETE_WINDOW", self.close)
        root.iconphoto(True, self.glyph("active", BLUE, 32))
        root.grid_rowconfigure(2, weight=1)
        root.grid_columnconfigure(1, weight=1)
        self.make_toolbar()
        self.make_library()
        self.make_console()
        self.make_menus()
        self.status = tk.Frame(root, bg=BAR, padx=12, pady=5)
        self.status.grid(row=3, columnspan=2, sticky="ew", pady=(1, 0))
        self.power_label = self.label(self.status, "", bold=True)
        self.power_label.pack(side="left")
        self.message = self.label(self.status, "")
        self.message.pack(side="left", padx=14)
        self.resolution = self.label(self.status, "")
        self.resolution.pack(side="right")
        self.select("m12")
        root.bind("<F11>", lambda _: self.fullscreen())
        root.bind("<Control-Alt-Return>", lambda _: self.fullscreen())
        root.bind("<Control-Alt_L>", lambda _: root.focus_set())
        root.bind("<Control-Alt_R>", lambda _: root.focus_set())
        root.bind("<Control-Shift-S>", lambda _: self.capture())
        self.poll_job = root.after(30, self.poll)

    def px(self, value):
        return round(value * self.scale)

    def glyph(self, name, color=INK, size=18):
        key = name, color, size
        if key not in self.images:
            self.images[key] = icon(name, color, self.px(size))
        return self.images[key]

    @staticmethod
    def label(parent, text, bold=False, **opts):
        return tk.Label(parent, text=text, bg=parent["bg"], fg=INK if bold else MUTED,
                        font=("Segoe UI", 10 if bold else 9, "bold" if bold else "normal"), **opts)

    def make_toolbar(self):
        self.toolbar = tk.Frame(self.root, bg=BAR, padx=7, pady=5)
        self.toolbar.grid(row=0, columnspan=2, sticky="ew", pady=(0, 1))
        actions = [
            ("on", "Power on", "#14824a", self.start), ("pause", "Pause", "#ab6905", self.pause),
            ("off", "Power off", "#be3a3a", self.stop), ("restart", "Restart", BLUE, self.restart),
            ("fit", "Fit", INK, self.toggle_fit), ("full", "Full screen", INK, self.fullscreen),
            ("capture", "Capture", INK, self.capture)]
        for key, title, color, command in actions:
            if key == "fit":
                tk.Frame(self.toolbar, width=1, bg=EDGE).pack(side="left", fill="y", padx=7, pady=4)
            button = tk.Button(self.toolbar, text=" " + title, compound="left", image=self.glyph(key, color),
                               bg=BAR, fg=INK, activebackground="#dce9f5", activeforeground=BLUE,
                               relief="flat", bd=0, padx=9, pady=6, command=command)
            button.pack(side="left", padx=1)
            button.bind("<Enter>", lambda e: e.widget.configure(bg="#e0ebf6"))
            button.bind("<Leave>", lambda e: e.widget.configure(bg=BAR))
            self.buttons[key] = button

    def make_menus(self):
        self.menu = tk.Menu(self.root)
        for title, actions in [
                ("File", [("Capture screen…", self.capture), ("Exit", self.close)]),
                ("View", [("Console", lambda: self.view("console")), ("Boot log", lambda: self.view("log")),
                          ("Toggle fit to window", self.toggle_fit), ("Full screen    F11", self.fullscreen)]),
                ("VM", [("Power on", self.start), ("Pause or resume", self.pause),
                        ("Restart", self.restart), ("Power off", self.stop)]),
                ("Tools", [("Recovery monitor…", self.monitor), ("Linux dashboard…", self.dashboard)]),
                ("Help", [("Console controls", self.help)])]:
            menu = tk.Menu(self.menu, tearoff=False)
            for text, command in actions:
                menu.add_command(label=text, command=command)
            self.menu.add_cascade(label=title, menu=menu)
        self.root.configure(menu=self.menu)

    def make_library(self):
        self.library = tk.Frame(self.root, bg="white", width=self.px(226))
        self.library.grid(row=1, column=0, rowspan=2, sticky="ns", padx=(0, 1))
        self.library.pack_propagate(False)
        self.label(self.library, "Library", True, anchor="w").pack(fill="x", padx=14, pady=(13, 8))
        self.label(self.library, "My Computer", anchor="w", image=self.glyph("computer", MUTED, 16),
                   compound="left", padx=4).pack(fill="x", padx=10, pady=(6, 4))
        for profile, (name, _, _) in PROFILES.items():
            btn = tk.Button(self.library, text="   " + name, compound="left", anchor="w", bd=0,
                            padx=self.px(32), pady=9, activebackground="#dcecff",
                            command=lambda p=profile: self.select(p))
            btn.pack(fill="x", padx=5)
            self.entries[profile] = btn
        tk.Frame(self.library, height=1, bg=EDGE).pack(fill="x", padx=14, pady=15)
        self.label(self.library, "Hardware", True).pack(anchor="w", padx=14, pady=(0, 6))
        self.fields = {}
        for label in ("CPU", "Memory", "Firmware", "Storage", "Network"):
            row = tk.Frame(self.library, bg="white")
            row.pack(fill="x", padx=14, pady=4)
            self.label(row, label).pack(side="left")
            item = self.label(row, "")
            item.configure(fg=INK)
            item.pack(side="right")
            self.fields[label] = item
        self.monitor_button = ttk.Button(self.library, text="Recovery monitor…", command=self.monitor)
        self.monitor_button.pack(fill="x", side="bottom", padx=12, pady=(5, 13))
        self.dashboard_button = ttk.Button(self.library, text="Linux dashboard…", command=self.dashboard)
        self.dashboard_button.pack(fill="x", side="bottom", padx=12)

    def make_console(self):
        self.tabs = tk.Frame(self.root, bg="#e5eaf0")
        self.tabs.grid(row=1, column=1, sticky="ew")
        self.views = {}
        for key, name in (("console", "Console"), ("log", "Boot log")):
            tab = tk.Button(self.tabs, text="  " + name, image=self.glyph(key, BLUE, 16), compound="left",
                            padx=16, pady=8, bd=0, activebackground="white", command=lambda k=key: self.view(k))
            tab.pack(side="left", padx=(1, 0), pady=(4, 0))
            self.views[key] = tab
        self.profile_caption = self.label(self.tabs, "")
        self.profile_caption.pack(side="right", padx=14)
        self.display = tk.Canvas(self.root, bg=SCREEN, highlightthickness=0, takefocus=1, width=1, height=1)
        self.display.bind("<Configure>", self.schedule_draw)
        self.display.bind("<ButtonPress-1>", self.grab)
        self.display.bind("<B1-Motion>", lambda e: self.display.scan_dragto(e.x, e.y, gain=1))
        self.display.bind("<KeyPress>", self.keypress)
        self.log_area = tk.Frame(self.root, bg=SCREEN)
        self.log = tk.Text(self.log_area, borderwidth=0, background=SCREEN, fg="#dce6f2", padx=18, pady=15,
                           font=("Consolas", 10), wrap="word", state="disabled", width=1, height=1)
        bar = ttk.Scrollbar(self.log_area, command=self.log.yview)
        self.log.configure(yscrollcommand=bar.set)
        bar.pack(side="right", fill="y")
        self.log.pack(fill="both", expand=True)
        self.view("console")

    def view(self, name):
        self.view_name = name
        for key, button in self.views.items():
            button.configure(bg="white" if key == name else self.tabs["bg"], fg=BLUE if key == name else INK)
        self.log_area.grid_forget()
        self.display.grid_forget()
        target = self.display if name == "console" else self.log_area
        target.grid(row=2, column=0 if self.full else 1, columnspan=2 if self.full else 1, sticky="nsew")
        if target is self.display:
            self.schedule_draw()

    def select(self, profile):
        if self.session or self.closing:
            return
        self.profile = profile
        name, cpu, disk = PROFILES[profile]
        self.root.title(f"{name}  –  XSX Workstation")
        self.profile_caption.configure(text=f"{profile.upper()}    /    Signed research guest")
        self.views["console"].configure(text="  " + name)
        for field, value in zip(self.fields.values(), (cpu, "1 GB", "UEFI · OVMF", disk, "Disconnected")):
            field.configure(text=value)
        self.write_log("", clear=True)
        self.frame = None
        self.verified = self.failure = ""
        self.view("console")
        self.update_state("off")

    def write_log(self, text, clear=False):
        self.log.configure(state="normal")
        if clear:
            self.log.delete("1.0", "end")
        if text:
            self.log.insert("end", text.rstrip() + "\n")
        self.log.see("end")
        self.log.configure(state="disabled")

    def update_state(self, state):
        self.state = state
        online = state in ("running", "paused")
        paused = state == "paused"
        title = {"off": "Powered off", "starting": "Starting", "running": "Running", "paused": "Paused",
                 "stopping": "Stopping", "failed": "Failed"}[state]
        self.power_label.configure(text="●  " + title, fg={"running": "#147340", "paused": "#a26207",
                                   "failed": "#b23131"}.get(state, MUTED))
        hint = self.failure or ("Signed kernel verified" if self.verified else
                                "Booting UEFI" if online or state == "starting" else "")
        self.message.configure(text=hint.splitlines()[0][:70] if hint else "")
        enabled = {"on": not self.session, "pause": online, "off": online or state == "starting",
                   "restart": online, "capture": self.frame is not None}
        for key, allowed in enabled.items():
            self.buttons[key].configure(state="normal" if allowed else "disabled")
        self.buttons["pause"].configure(text=" Resume" if paused else " Pause",
                                        image=self.glyph("on", "#14824a") if paused else self.glyph("pause", "#ab6905"))
        for profile, btn in self.entries.items():
            selected = self.profile == profile
            btn.configure(state="disabled" if self.session and not selected else "normal",
                          fg=BLUE if selected else INK, bg="#dbedff" if selected else "white",
                          image=self.glyph("active" if selected and online else "computer", BLUE if selected else MUTED))
        self.schedule_draw()

    def start(self):
        if self.session or self.closing:
            return
        self.verified = self.failure = ""
        self.frame = None
        self.view("console")
        self.write_log(f"Starting {PROFILES[self.profile][0]}    /    OVMF    /    {self.profile.upper()}", True)
        try:
            self.session = Session(self.profile)
        except OSError as exc:
            self.failure = str(exc)
            self.write_log(str(exc))
            self.update_state("failed")
            return
        self.update_state("starting")

    def pause(self):
        if self.session and self.state in ("paused", "running"):
            self.session.send("resume" if self.state == "paused" else "pause")

    def restart(self):
        if self.session and self.state in ("running", "paused"):
            self.restarting = True
            self.stop()

    def stop(self):
        if self.session and self.state != "stopping":
            self.session.send("stop")
            self.update_state("stopping")
            active = self.session

            def timeout():
                if self.session is active and active.process.poll() is None:
                    active.process.terminate()

            self.root.after(10000, timeout)

    def poll(self):
        while self.session:
            try:
                kind, value = self.session.events.get_nowait()
            except queue.Empty:
                break
            if kind == "exit":
                self.session = None
                self.frame = None
                self.verified = ""
                if self.closing:
                    self.root.destroy()
                    return
                if value and not self.failure:
                    self.failure = f"Guest exited with code {value}. See Boot log."
                    self.write_log(self.failure)
                self.update_state("failed" if self.failure else "off")
                if self.restarting:
                    self.restarting = False
                    if not self.failure:
                        self.start()
                break
            if kind == "frame":
                self.frame = value
                self.buttons["capture"].configure(state="normal")
                self.schedule_draw()
            elif kind == "state":
                if value != "stopped" and self.state != "stopping":
                    self.update_state(value)
            else:
                self.write_log(value)
                if kind == "verified":
                    self.verified = value
                    self.update_state(self.state)
                elif kind == "error":
                    self.failure = value
        self.poll_job = self.root.after(30, self.poll)

    def close(self):
        self.closing = True
        self.restarting = False
        if self.session:
            self.stop()
        else:
            self.root.after_cancel(self.poll_job)
            if self.resize_job:
                self.root.after_cancel(self.resize_job)
            self.root.destroy()

    def toggle_fit(self):
        self.fit.set(not self.fit.get())
        self.buttons["fit"].configure(text=" Fit" if self.fit.get() else " 1:1")
        self.schedule_draw()

    def fullscreen(self):
        self.full = not self.full
        for panel in (self.toolbar, self.library, self.tabs, self.status):
            panel.grid_remove() if self.full else panel.grid()
        self.root.configure(menu="" if self.full else self.menu)
        self.root.attributes("-fullscreen", self.full)
        self.view("console")
        self.display.focus_set()

    def grab(self, event):
        self.display.focus_set()
        self.display.scan_mark(event.x, event.y)

    def keypress(self, event):
        if self.full and event.keysym == "Escape":
            self.fullscreen()
            return "break"
        if event.keysym in KEYS and self.session and self.state == "running" and not event.state & 0x4:
            self.session.send("key " + KEYS[event.keysym])
            return "break"

    def schedule_draw(self, _event=None):
        if not self.resize_job:
            self.resize_job = self.root.after(20, self.draw)

    def draw(self):
        self.resize_job = None
        canvas = self.display
        w, h = canvas.winfo_width(), canvas.winfo_height()
        canvas.delete("all")
        if self.frame is None:
            self.photo = None
            self.resolution.configure(text="")
            canvas.configure(scrollregion=(0, 0, w, h))
            canvas.create_image(w//2, h//2-58, image=self.glyph("computer", "#7b90a5", 60))
            canvas.create_text(w//2, h//2, text=PROFILES[self.profile][0], fill="white", font=("Segoe UI", 18, "bold"))
            info = {"off": "Power on to start the signed research guest.", "starting": "Starting UEFI firmware…",
                    "failed": "Startup failed. See the boot log.", "stopping": "Powering off…"}
            canvas.create_text(w//2, h//2+38, text=info.get(self.state, "Waiting for the first display frame…"),
                               fill="#b4c4d5", font=("Segoe UI", 11))
            return
        iw, ih = self.frame.size
        ratio = min(w / iw, h / ih) if self.fit.get() else 1
        size = max(1, round(iw * ratio)), max(1, round(ih * ratio))
        image = self.frame if size == (iw, ih) else self.frame.resize(size, Image.Resampling.BILINEAR)
        self.photo = ImageTk.PhotoImage(image)
        width, height = max(size[0], w), max(size[1], h)
        canvas.configure(scrollregion=(0, 0, width, height))
        canvas.create_image(width//2, height//2, image=self.photo)
        if self.state == "paused":
            canvas.create_rectangle(14, 14, 111, 46, fill="#ffe2a7", outline="")
            canvas.create_text(63, 30, text="Ⅱ   Paused", fill="#624312", font=("Segoe UI", 10, "bold"))
        self.resolution.configure(text=f"{iw} × {ih}    /    {ratio:.0%}    /    F11 full screen")

    def capture(self):
        frame = self.frame
        if frame is None:
            return
        path = filedialog.asksaveasfilename(parent=self.root, title="Save guest display", defaultextension=".png",
                   filetypes=[("PNG image", "*.png")], initialfile=f"{self.profile}-{datetime.now():%Y%m%d-%H%M%S}.png")
        if path:
            try:
                frame.save(path, format="PNG")
            except OSError as exc:
                messagebox.showerror("Capture failed", str(exc), parent=self.root)

    def run_tool(self, button, command):
        if button.instate(["disabled"]):
            return
        try:
            process = subprocess.Popen(command, cwd=ROOT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        except OSError as exc:
            messagebox.showerror("Launch failed", str(exc), parent=self.root)
            return
        button.state(["disabled"])

        def watch():
            if process.poll() is None:
                self.root.after(500, watch)
                return
            button.state(["!disabled"])
            if process.returncode:
                messagebox.showerror("Launch failed", f"Process exited with code {process.returncode}.", parent=self.root)

        watch()

    def monitor(self):
        self.run_tool(self.monitor_button, ["powershell.exe", "-NoProfile", "-NonInteractive", "-File",
                                            str(ROOT / "launch-xsx.ps1"), "-Monitor"])

    def dashboard(self):
        self.run_tool(self.dashboard_button, [str(ROOT / "build/Release/xsx.exe"), "dashboard"])

    def help(self):
        messagebox.showinfo("XSX Workstation",
            "Choose a lab while powered off. Click the console for arrow, Enter, Tab, Space and Escape keys. "
            "Press Ctrl+Alt to release keys. F11 toggles full screen. In 1:1 view drag to pan.\n\n"
            "The signed kernels end on a diagnostic screen. Linux dashboard opens a separate interactive guest. "
            "Recovery monitor starts a fresh WHP session. Xbox Home is unavailable.", parent=self.root)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--power-on", action="store_true")
    args = parser.parse_args()
    root = tk.Tk()
    workstation = Workstation(root)
    if args.power_on:
        root.after(100, workstation.start)
    root.mainloop()


if __name__ == "__main__":
    main()

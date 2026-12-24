"""Live Home readiness view. Only the research guest supplies display pixels."""
from pathlib import Path
import queue
import threading
import tkinter as tk
from tkinter import messagebox, ttk

from PIL import Image, ImageTk

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from . import check_home
from m28 import monitor


INK, MUTED, BLUE = "#1c3045", "#516579", "#0069b5"
AMBER, GREEN, ERROR = "#9b5100", "#147340", "#ac2938"


class HomeView(tk.Frame):
    def __init__(self, parent, monitor_button, *, provider=None):
        super().__init__(parent, bg="#f5f7fa", padx=20, pady=8)
        self.provider = provider
        self.monitor_button = monitor_button
        self.archive = monitor.ROOT / "OSU1_ZipDrop" / "OSU1.zip"
        self.result = self.pixels = self.photo = self.job = self.stop = None
        self.columnconfigure(0, weight=1)
        self.rowconfigure(2, weight=1)
        tk.Label(self, text="Xbox Home readiness", bg=self["bg"], fg=INK,
                 font=("Segoe UI", 16, "bold")).grid(row=0, column=0, sticky="w")
        self.run_button = ttk.Button(self, text="Run live check", command=self.start)
        self.run_button.grid(row=0, column=1, sticky="e")
        self.headline = tk.Label(self, text="No check run", bg=self["bg"], fg=MUTED,
                                 font=("Segoe UI", 11, "bold"))
        self.headline.grid(row=1, column=0, sticky="w", pady=(2, 6))
        self.services = None
        self.service_button = ttk.Button(self, text="WHP services…", command=self.show_services, state="disabled")
        self.service_button.grid(row=1, column=1, sticky="e", pady=(2, 6))
        self.screen = tk.Canvas(self, highlightthickness=0, bg="#0d1725", width=1, height=1)
        self.screen.grid(row=2, column=0, sticky="nsew")
        self.screen.bind("<Configure>", self.redraw)
        panel = tk.Frame(self, bg="white", padx=16, pady=2)
        panel.grid(row=2, column=1, sticky="ns", padx=(12, 0))
        self.fields = {}
        for i, (key, caption) in enumerate((
                ("chain", "Research boot"), ("media", "Recovery packages"),
                ("publisher", "Xbox publisher"), ("system", "SystemOS read"),
                ("platform", "Console services"), ("execution", "Home execution"))):
            panel.rowconfigure(i, weight=1)
            row = tk.Frame(panel, bg="white")
            row.grid(row=i, column=0, sticky="ew", pady=1)
            tk.Label(row, text=caption, anchor="w", fg=MUTED, bg="white", pady=0,
                     font=("Segoe UI", 9)).pack(fill="x")
            value = tk.Label(row, text="—", anchor="w", width=25, fg=INK, bg="white", pady=0,
                             font=("Segoe UI", 10, "bold"))
            value.pack(fill="x")
            self.fields[key] = value
        self.caption = tk.Label(self, bg=self["bg"], fg=MUTED, text="WHP research display",
                                font=("Segoe UI", 9))
        self.caption.grid(row=3, column=0, sticky="w", pady=(3, 5))
        self.open_button = ttk.Button(self, text="Open session…", command=self.open_session, state="disabled")
        self.open_button.grid(row=3, column=1, sticky="e", pady=(3, 5))
        self.detail = tk.Label(self, bg=self["bg"], fg=INK, anchor="w", justify="left", height=3,
                               text="Test the clock and processor IDs in a signed VM, then compare a separate recovery "
                                    "guest's inventory with OSU1.zip. This read-only check cannot launch Xbox SystemOS.")
        self.detail.grid(row=4, columnspan=2, sticky="ew")
        self.bind("<Configure>", lambda e: self.detail.configure(wraplength=max(200, e.width - 44)))

    def redraw(self, _event=None):
        canvas = self.screen
        w, h = canvas.winfo_width(), canvas.winfo_height()
        self.event_generate("<<HomeDisplay>>")
        canvas.delete("all")
        if self.pixels is None:
            self.photo = None
            canvas.create_text(w//2, h//2, text="Waiting for the research guest" if self.stop else "WHP research display",
                               font=("Segoe UI", 12), fill="#a3b6ca", width=max(1, w - 24), justify="center")
            return
        scale = min(w / 1280, h / 720)
        size = max(1, round(1280 * scale)), max(1, round(720 * scale))
        image = Image.frombytes("RGB", (1280, 720), self.pixels)
        self.photo = ImageTk.PhotoImage(image.resize(size, Image.Resampling.BILINEAR))
        canvas.create_image(w//2, h//2, image=self.photo)

    def start(self):
        if self.stop:
            return
        if self.monitor_button.instate(["disabled"]):
            self.detail.configure(text="Close the Recovery monitor before starting another WHP session.")
            return
        self.result = self.pixels = self.services = None
        self.service_button.configure(text="WHP services…", state="disabled")
        self.open_button.state(["disabled"])
        self.monitor_button.state(["disabled"])
        self.run_button.state(["disabled"])
        self.headline.configure(text="Checking signed VM services…", fg=BLUE)
        self.caption.configure(text="Waiting for a live frame")
        self.detail.configure(text="Checking processor IDs, shared time, pause and resume in a separate signed guest.")
        for field in self.fields.values():
            field.configure(text="—", fg=INK)
        self.stop = threading.Event()
        self.redraw()
        self.updates = queue.SimpleQueue()
        self.count = 0
        # Bound display memory to one pending frame. Events are delivered in order.
        self.frames = queue.Queue(maxsize=1)
        threading.Thread(target=self.worker,
                         args=(self.archive, self.provider, self.stop, self.frames, self.updates)).start()
        self.job = self.after(50, self.poll)

    @staticmethod
    def worker(archive, provider, stop, frames, updates):
        def display(number, pixels):
            try:
                frames.get_nowait()
            except queue.Empty:
                pass
            frames.put_nowait((number, pixels))

        try:
            result = check_home.review_live(archive, provider=provider, stop=stop,
                        progress=lambda kind, value: updates.put((kind, value)), display=display)
        except Exception as exc:
            updates.put(("error", str(exc)))
        else:
            updates.put(("result", result))

    def latest_frame(self):
        try:
            number, self.pixels = self.frames.get_nowait()
        except queue.Empty:
            pass
        else:
            self.caption.configure(text=f"Live WHP research display    /    Round {number}")
            self.redraw()

    def poll(self):
        self.job = None
        self.latest_frame()
        while True:
            try:
                kind, value = self.updates.get_nowait()
            except queue.Empty:
                break
            if kind == "vm_services":
                self.services = value
                self.service_button.configure(text="WHP clock and CPUs passed…", state="normal")
                self.headline.configure(text="Starting the recovery guest…")
                self.detail.configure(text="Checking signed research stages and processor entries.")
            elif kind == "entry.taken":
                self.headline.configure(text=f"Research stage {value[-1]} of 3 entered")
            elif kind == "media.integrity":
                self.count += 1
                self.headline.configure(text=f"Reading package {self.count} of 46")
                self.detail.configure(text=value)
            elif kind == "archive":
                self.headline.configure(text="Matching the recovery archive…")
                self.detail.configure(text="Comparing all 46 packages by name, size and SHA-256 before any provider read.")
                self.caption.configure(text=f"Last research frame    /    {value} frames captured")
            elif kind in ("result", "error"):
                self.stop = None
                self.run_button.state(["!disabled"])
                self.monitor_button.state(["!disabled"])
                if kind == "error":
                    self.pixels = None
                    self.redraw()
                    self.caption.configure(text="No verified session")
                    self.headline.configure(text="Check failed", fg=ERROR)
                    self.detail.configure(text=value)
                else:
                    self.latest_frame()
                    self.show_result(value)
                return
        self.job = self.after(50, self.poll)

    def show_result(self, result):
        self.result = result
        self.open_button.state(["!disabled"])
        access = result["system_read"]
        status = access["status"]
        read_label = {"ProviderUnavailable": "No provider", "AccessDenied": "Denied",
                      "ReadFailed": "Read failed", "SourceMismatch": "Image mismatch",
                      "StructureInspected": "Structure inspected"}[status]
        reviewed = status == "StructureInspected"
        failed = status in ("ReadFailed", "SourceMismatch")
        self.headline.configure(text="SystemOS check failed" if failed else "Xbox Home blocked",
                                fg=ERROR if failed else AMBER)
        self.fields["chain"].configure(text=f"{len(result['research_stages'])} stages · 8 processors", fg=GREEN)
        self.fields["media"].configure(text=f"{access['matched_packages']} of 46 matched", fg=GREEN)
        self.fields["publisher"].configure(text="No trusted publisher", fg=AMBER)
        self.fields["system"].configure(text=read_label, fg=GREEN if reviewed else ERROR if failed else AMBER)
        self.fields["platform"].configure(text="Unavailable", fg=AMBER)
        self.fields["execution"].configure(text="Not authorized", fg=AMBER)
        self.caption.configure(text=f"Research session    /    {Path(result['session']).parent.name}")
        self.detail.configure(text=access["reason"] + " Xbox Home requires publisher trust, execution authorization "
                                   "and a supported SystemOS platform.")

    def show_services(self):
        if self.services:
            messagebox.showinfo("Signed WHP guest", self.services, parent=self.winfo_toplevel())

    def open_session(self):
        if self.result:
            monitor.show_platform(self.winfo_toplevel(), Path(self.result["session"]), self.archive,
                                  system_provider=self.provider)

    def close(self):
        if self.stop:
            self.stop.set()
        if self.job:
            self.after_cancel(self.job)

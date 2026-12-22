"""XSX Workstation, a tabbed console for local virtual machines."""
from collections import deque
from dataclasses import dataclass, field
import argparse
from datetime import datetime
import queue
import subprocess
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from PIL import Image, ImageDraw, ImageTk

if not __package__:
    import sys
    from pathlib import Path

    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from . import machine_manager as manager, vm_library
from .gamepad import Gamepad
from .workspace_views import StartPage, Tabs, materials
from .recovery_panel import RecoveryPanel
from .home_view import HomeView
from .vm_console import DESKTOP_KEYS, KEYS, ROOT, Session


PROTECTED = {"home", "dashboard"}
PROFILES = {"dashboard": ("Research OS", "8 processors", "64 MB · ext2"),
            "m12": ("Recovery Lab", "8 processors", "8 GB · Read only"),
            "m11": ("Kernel Lab", "1 processor", "No recovery disk"),
            "ssd": ("Standalone SSD", "8 processors", "1 TB · Copy"),
            "ubuntu": ("Ubuntu", "8 processors", "Snapshot"),
            "windows": ("Windows Server", "8 processors", "Snapshot")}
TITLES = {"start": "Home", **{p: v[0] for p, v in PROFILES.items()}, "log": "Boot log",
          "home": "Main Home OS", "monitor": "Recovery monitor", "approved": "Microsoft materials"}
STATES = {"off": "Powered off", "starting": "Starting", "running": "Running", "paused": "Paused",
          "stopping": "Stopping", "failed": "Failed"}
MEMORY = {"ssd": "3 GB", "ubuntu": "16 GB", "windows": "6 GB"}
DESKTOPS = {"ubuntu", "windows"}


@dataclass
class Guest:
    profile: str
    state: str = "off"
    session: Session | None = None
    frame: Image.Image | None = None
    failure: str = ""
    verified: str = ""
    timer: str = "—"
    restarting: bool = False
    log: deque = field(default_factory=lambda: deque(maxlen=3000))


INK, MUTED, BLUE = "#1c3045", "#516579", "#0069b5"
BAR, EDGE, SCREEN = "#f5f7fa", "#cbd3de", "#10151c"


def icon(name, color, size):
    """Small vector toolbar glyphs, rasterized at the display scale."""
    image = Image.new("RGBA", (96, 96))
    draw = ImageDraw.Draw(image)

    def line(*coords):
        draw.line(coords, color, 8, joint="curve")

    if name == "start":
        line(7, 46, 48, 10, 89, 46)
        line(20, 38, 20, 83, 39, 83, 39, 57, 57, 57, 57, 83, 76, 83, 76, 38)
    elif name == "approved":
        line(8, 81, 8, 20, 38, 20, 50, 33, 88, 33, 88, 81, 8, 81)
    elif name == "on":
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
    def __init__(self, root, *, system_provider=None):
        self.root = root
        self.profiles = dict(PROFILES)
        self.titles = dict(TITLES)
        self.custom = {}
        self.hidden = manager.hidden_profiles().intersection(PROFILES) - PROTECTED
        for record in vm_library.list_machines():
            self.add_record(record)
        self.guests = {key: Guest(key) for key in self.profiles}
        self.guest = self.guests["dashboard"]
        self.photo = self.resize_job = None
        self.gamepad = Gamepad()
        self.closing = self.full = False
        self.fit = tk.BooleanVar(value=True)
        self.images, self.buttons, self.entries = {}, {}, {}
        self.scale = max(1, root.winfo_fpixels("1i") / 96)
        root.option_add("*Font", ("Segoe UI", 10))
        root.configure(bg=EDGE)
        width = min(self.px(1380), root.winfo_screenwidth() - 40)
        height = min(self.px(890), root.winfo_screenheight() - 108)
        root.geometry(f"{width}x{height}" + ("+12+4" if width < self.px(900) else ""))
        self.compact = self.short = None
        root.minsize(min(width, self.px(680)), min(height, self.px(560)))
        root.protocol("WM_DELETE_WINDOW", self.close)
        root.iconphoto(True, self.glyph("active", BLUE, 32))
        root.grid_rowconfigure(2, weight=1)
        root.grid_columnconfigure(1, weight=1)
        self.make_toolbar()
        self.make_library()
        self.home_area = tk.Frame(root, bg=BAR)
        self.home_port = tk.Canvas(self.home_area, highlightthickness=0, width=1, height=1)
        self.home_scroll = ttk.Scrollbar(self.home_area, command=self.home_port.yview)
        self.home_port.configure(yscrollcommand=self.home_scroll.set)
        self.home_port.pack(side="left", fill="both", expand=True)
        self.home = HomeView(self.home_port, self.monitor_button, provider=system_provider)
        self.home_window = self.home_port.create_window(0, 0, anchor="nw", window=self.home, width=1, height=1)
        self.home_port.bind("<Configure>", lambda _: self.home_port.after_idle(self.size_home))
        self.home.bind("<<HomeDisplay>>", self.update_capture)
        self.make_console()
        visible = {"home": ("Main Home OS", "—", "Authorization required"),
                   **{p: data for p, data in self.profiles.items() if p not in self.hidden}}
        self.start_page = StartPage(root, visible, self.activate, self.launch, self.glyph, self.px, self.manage)
        self.start_page.table.set("home", "power", "Blocked")
        self.start_page.table.bind("<Button-3>", self.context_menu)
        self.start_page.table.bind("<<TreeviewSelect>>", lambda _: self.selection_info(), add=True)
        self.start_page.table.bind("<Delete>", lambda _: self.manage("delete", self.selected_machine()))
        self.approved = materials(root)
        self.recovery = RecoveryPanel(root, open_home=lambda: self.view("home"))
        self.make_menus()
        self.status = tk.Frame(root, bg=BAR, padx=12, pady=5)
        self.status.grid(row=4, columnspan=2, sticky="ew", pady=(1, 0))
        self.power_label = self.label(self.status, "", bold=True)
        self.power_label.pack(side="left")
        self.message = self.label(self.status, "")
        self.message.pack(side="left", padx=14)
        self.resolution = self.label(self.status, "")
        self.resolution.pack(side="right")
        self.view_name = "start"
        self.view("start")
        self.layout(width, height)
        root.bind("<Configure>", self.resize_window)
        root.bind("<Control-w>", lambda _: self.close_tab())
        root.bind("<Control-Tab>", lambda _: self.tabs.cycle(1))
        root.bind("<Control-Shift-Tab>", lambda _: self.tabs.cycle(-1))
        root.bind("<Control-n>", lambda _: self.manage("new"))
        root.bind("<Control-t>", lambda _: self.activate("start"))
        root.bind("<F11>", lambda _: self.fullscreen())
        root.bind("<Control-Alt-Return>", lambda _: self.fullscreen())
        root.bind("<Control-Alt_L>", lambda _: root.focus_set())
        root.bind("<Control-Alt_R>", lambda _: root.focus_set())
        root.bind("<Control-Shift-S>", lambda _: self.capture())
        self.poll_job = root.after(30, self.poll)

    @property
    def profile(self):
        return self.guest.profile

    @property
    def state(self):
        return self.guest.state

    @property
    def session(self):
        return self.guest.session

    @property
    def frame(self):
        return self.guest.frame

    @property
    def verified(self):
        return self.guest.verified

    @property
    def failure(self):
        return self.guest.failure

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
                ("File", [("New virtual machine…    Ctrl+N", lambda: self.manage("new")),
                          ("Restore a VM…", lambda: self.manage("restore")),
                          ("Workstation Home    Ctrl+T", lambda: self.activate("start")),
                          ("Close tab    Ctrl+W", self.close_tab), ("Capture screen…", self.capture),
                          ("Exit", self.close)]),
                ("Machine", []),
                ("View", [("Console", lambda: self.view("console")), ("Boot log", lambda: self.view("log")),
                          ("Toggle fit to window", self.toggle_fit), ("Full screen    F11", self.fullscreen)]),
                ("VM", [("Power on", self.start), ("Pause or resume", self.pause),
                        ("Restart", self.restart), ("Shut down guest", self.shutdown), ("Power off", self.stop),
                        ("CD/DVD settings…", lambda: self.manage("media", self.selected_machine())),
                        ("Remove from Library…", lambda: self.manage("remove", self.selected_machine())),
                        ("Delete VM…", lambda: self.manage("delete", self.selected_machine()))]),
                ("Tools", [("Xbox Home check", lambda: self.activate("home")), ("Recovery monitor", self.monitor),
                           ("Microsoft materials", lambda: self.activate("approved")),
                           ("Build research ISO…", lambda: manager.build_iso(self)),
                           ("Diagnostic launchers…", self.diagnostics)]),
                ("Help", [("Console controls", self.help)])]:
            menu = tk.Menu(self.menu, tearoff=False)
            if title == "Machine":
                self.machine_menu = menu
                self.populate_menu()
            for text, command in actions:
                menu.add_command(label=text, command=command)
            self.menu.add_cascade(label=title, menu=menu)
        self.root.configure(menu=self.menu)

    def make_library(self):
        self.library = tk.Frame(self.root, bg="white", width=self.px(226), height=self.px(208))
        self.library.pack_propagate(False)
        self.machines = tk.Frame(self.library, bg="white")
        self.hardware = tk.Frame(self.library, bg="white")
        self.controls = tk.Frame(self.library, bg="white")
        self.label(self.machines, "Library", True, anchor="w").pack(fill="x", padx=14, pady=(10, 4))
        tk.Button(self.machines, text="  My Computer", relief="flat", bd=0, bg="white", fg=INK,
                  anchor="w", image=self.glyph("computer", MUTED, 16), compound="left", padx=4,
                  command=lambda: self.activate("start")).pack(fill="x", padx=9, pady=(1, 2))
        region = tk.Frame(self.machines, bg="white")
        region.pack(fill="both", expand=True)
        self.nav = tk.Canvas(region, height=self.px(150), width=1, bg="white", highlightthickness=0)
        self.nav_scroll = ttk.Scrollbar(region, command=self.nav.yview)
        self.nav.configure(yscrollcommand=self.nav_scroll.set)
        self.nav.pack(side="left", expand=True, fill="both")
        self.entry_list = tk.Frame(self.nav, bg="white")
        listing = self.nav.create_window(0, 0, window=self.entry_list, anchor="nw")
        self.nav.bind("<Configure>", lambda e: self.nav.itemconfigure(listing, width=e.width))
        self.entry_list.bind("<Configure>", lambda _: self.nav.configure(scrollregion=self.nav.bbox("all")))
        tk.Button(self.entry_list, text="   Main Home OS", compound="left", bd=0, anchor="w",
                  padx=self.px(13), pady=1, image=self.glyph("computer", MUTED), bg="white", fg=INK,
                  command=lambda: self.activate("home")).pack(fill="x", padx=4)
        for p in self.profiles:
            if p not in self.hidden:
                self.add_entry(p)
        self.label(self.hardware, "Hardware", True).pack(anchor="w", padx=14, pady=(10, 4))
        self.fields = {}
        for label in ("CPU", "Memory", "Boot", "Storage", "Network", "ACPI timer", "Controller"):
            row = tk.Frame(self.hardware, bg="white")
            row.pack(fill="x", padx=14, pady=1)
            self.label(row, label).pack(side="left")
            item = self.label(row, "")
            item.configure(fg=INK)
            item.pack(side="right")
            self.fields[label] = item
        self.monitor_button = ttk.Button(self.controls, text="Recovery monitor", command=self.monitor)
        self.monitor_button.pack(fill="x", side="bottom", padx=12, pady=(5, 13))
        self.tips = self.label(self.controls, "", anchor="w", justify="left", wraplength=self.px(198))
        self.tips.pack(side="bottom", fill="x", padx=13, pady=4)

    def populate_menu(self):
        self.machine_menu.delete(0, "end")
        for key in self.entries:
            self.machine_menu.add_command(label=self.titles[key], command=lambda p=key: self.activate(p))

    def selection_info(self):
        if self.view_name != "start":
            return
        key = self.start_page.table.focus()
        if key == "home":
            values = ("—", "—", "Unavailable", "—", "—", "—", "—")
            hint = "Main Home OS is protected. Xbox execution requires authorization."
        elif key in self.profiles:
            _, cpu, disk = self.profiles[key]
            record = self.custom.get(key)
            memory = f"{record['memory_mb']:,} MiB" if record else MEMORY.get(key, "1 GB")
            values = (cpu, memory, "Linux · WHP" if key == "dashboard" else "UEFI", disk,
                      "Isolated" if key == "dashboard" else "Disconnected", self.guests[key].timer, "—")
            hint = ("Research OS is protected. This profile runs the Linux dashboard." if key == "dashboard"
                    else "Disk changes are temporary." if key in DESKTOPS else
                    "Persistent virtual disk. Power off to change CD/DVD media." if record
                    else "This guest finishes on a diagnostic screen.")
        else:
            return
        for field, value in zip(self.fields.values(), values, strict=True):
            field.configure(text=value)
        self.tips.configure(text=hint)

    def selected_machine(self):
        if self.view_name == "start":
            return self.start_page.table.focus()
        return self.profile if self.view_name in ("log", "console") else self.view_name

    def add_entry(self, key):
        title = self.titles[key]
        short = title if len(title) <= 20 else title[:18] + "…"
        button = tk.Button(self.entry_list, text="   " + short, compound="left", anchor="w", bd=0,
                           padx=self.px(13), pady=1, activebackground="#dcecff",
                           command=lambda: self.select(key))
        button.bind("<Double-Button-1>", lambda _: self.launch(key))
        button.bind("<Button-3>", lambda e: self.context_menu(e, key))
        button.bind("<MouseWheel>", lambda e: self.nav.yview_scroll(-int(e.delta / 120), "units"))
        button.pack(fill="x", padx=4)
        self.entries[key] = button
        if len(self.entries) > 5:
            self.nav_scroll.pack(side="right", fill="y", before=self.nav)

    def context_menu(self, event, key=None):
        if not key:
            key = self.start_page.table.identify_row(event.y)
            if not key:
                return
            self.start_page.table.selection_set(key)
            self.start_page.table.focus(key)
        if key == "home":
            self.activate("home")
            return
        menu = tk.Menu(self.root, tearoff=False)
        menu.add_command(label="Open tab", command=lambda: self.activate(key))
        menu.add_command(label="Power on", command=lambda: self.launch(key),
                         state="disabled" if self.guests[key].session else "normal")
        if key in self.custom:
            menu.add_command(label="CD/DVD settings…", command=lambda: self.manage("media", key))
        menu.add_separator()
        if key not in PROTECTED:
            menu.add_command(label="Remove from Library…", command=lambda: self.manage("remove", key))
            menu.add_command(label="Delete VM…", command=lambda: self.manage("delete", key))
        try:
            menu.tk_popup(event.x_root, event.y_root)
        finally:
            menu.destroy()

    def add_record(self, record):
        key = record["id"]
        self.custom[key] = record
        self.profiles[key] = record["name"], f"{record['cpus']} vCPU", manager.disk_label(record)
        self.titles[key] = record["name"]

    def register(self, record):
        self.add_record(record)
        key = record["id"]
        if key not in self.guests:
            self.guests[key] = Guest(key)
            self.tabs.add(key, self.titles[key], self.glyph)
        self.include_profile(key)

    def include_profile(self, key):
        name, cpu, disk = self.profiles[key]
        table = self.start_page.table
        if key not in self.entries:
            self.add_entry(key)
            table.insert("", "end", iid=key, text="  " + name)
        table.item(key, values=(STATES[self.guests[key].state], cpu, disk))
        table.selection_set(key)
        table.focus(key)
        table.see(key)
        self.populate_menu()
        self.refresh_library()

    def manage(self, action, key=None):
        if self.closing:
            return
        if self.full:
            self.fullscreen()
        if action == "new":
            return manager.media_dialog(self)
        if action == "restore":
            return manager.restore_dialog(self, PROFILES)
        if key in PROTECTED and action in ("remove", "delete"):
            messagebox.showinfo("Protected VM", f"{self.titles[key]} is protected.", parent=self.root)
            return
        if key not in self.entries:
            return
        if self.guests[key].session:
            messagebox.showinfo("VM in use", "Shut down the guest before changing its media or removing it.",
                                parent=self.root)
            return
        if action == "media":
            if key in self.custom:
                return manager.media_dialog(self, self.custom[key])
            messagebox.showinfo("Fixed boot media", "Choose New VM to use your own installer ISO.", parent=self.root)
            return
        if action == "delete":
            detail = ("Permanently erase this VM, including its virtual disk and firmware settings? "
                      "The source ISO will be kept." if key in self.custom else
                      "Delete this built-in entry from the Library? Its shared boot files and source disk "
                      "will be kept. Restore can recreate the entry.")
            if not messagebox.askokcancel("Delete " + self.titles[key], detail, icon="warning",
                                          default="cancel", parent=self.root):
                return
        elif action != "remove" or not messagebox.askokcancel(
                "Remove from Library", f"Remove {self.titles[key]} from the Library?\n\n"
                "All disks are kept. Choose Restore to bring it back.", parent=self.root):
            return
        try:
            if key in self.custom:
                operation = vm_library.delete_machine if action == "delete" else vm_library.remove_machine
                manager.apply(operation, key)
            else:
                manager.apply(manager.save_hidden, self.hidden | {key})
                self.hidden.add(key)
        except (OSError, ValueError) as exc:
            messagebox.showerror("Remove failed", str(exc), parent=self.root)
            return
        self.activate("start")
        if key in self.tabs.order:
            self.tabs.drop(key)
        self.entries.pop(key).destroy()
        if len(self.entries) <= 5:
            self.nav_scroll.pack_forget()
        if self.profile == key:
            self.guest = self.guests[next(iter(self.entries), "dashboard")]
        if key in self.custom:
            self.tabs.items.pop(key).destroy()
            for mapping in (self.custom, self.profiles, self.guests, self.titles, self.tabs.buttons, self.tabs.crosses):
                del mapping[key]
        table = self.start_page.table
        table.delete(key)
        if table.get_children():
            first = table.get_children()[0]
            table.selection_set(first)
            table.focus(first)
        self.populate_menu()
        self.view("start")

    def shutdown(self):
        if self.profile in self.custom and self.view_name in ("console", "log") and self.state == "running":
            self.session.send("shutdown")
            self.message.configure(text="ACPI shutdown requested. Waiting for the guest.")

    def resize_window(self, event):
        if event.widget is self.root and not self.full:
            self.layout(event.width, event.height)

    def size_home(self):
        width, visible = self.home_port.winfo_width(), self.home_port.winfo_height()
        height = max(visible, self.home.winfo_reqheight())
        if height > visible:
            self.home_scroll.pack(side="right", fill="y", before=self.home_port)
        else:
            self.home_scroll.pack_forget()
            self.home_port.yview_moveto(0)
        self.home_port.itemconfigure(self.home_window, width=width, height=height)
        self.home_port.configure(scrollregion=(0, 0, width, height))

    def layout(self, width, height):
        # Reuse the same controls and status fields on portrait displays.
        compact = width < self.px(900)
        short = compact and height < self.px(770)
        if (compact, short) == (self.compact, self.short):
            return
        self.compact, self.short = compact, short
        if self.view_name == "library":
            self.view("console")
        self.library.grid_forget()
        self.views["library"].pack_forget()
        for button in self.buttons.values():
            button.configure(padx=2 if compact else 9)
        for group in (self.machines, self.hardware, self.controls):
            group.pack_forget()
            group.place_forget()
        if compact:
            self.nav.configure(height=self.px(146))
            if short:
                self.views["library"].pack(side="right", padx=1, fill="y")
            else:
                self.library.grid(row=3, column=0, columnspan=2, sticky="ew", pady=(1, 0))
            for column, group in enumerate((self.machines, self.hardware, self.controls)):
                group.place(relx=column / 3, relwidth=1 / 3, relheight=1)
            self.profile_caption.pack_forget()
        else:
            self.library.grid(row=1, column=0, columnspan=1, rowspan=2, sticky="ns", padx=(0, 1), pady=0)
            self.nav.configure(height=self.px(185))
            self.machines.pack(fill="x")
            self.hardware.pack(fill="x")
            self.controls.pack(side="bottom", fill="x")
        self.tabs.arrange()

    def make_console(self):
        self.tabs = Tabs(self.root, self.titles, self.activate, self.close_tab, self.glyph, self.px)
        self.tabs.grid(row=1, column=1, sticky="ew")
        self.views = self.tabs.buttons
        self.views["library"] = self.tabs.library
        self.views["console"] = self.views["dashboard"]
        self.profile_caption = self.label(self.tabs, "")
        self.display = tk.Canvas(self.root, bg=SCREEN, highlightthickness=0, takefocus=1, width=1, height=1)
        self.display.bind("<Configure>", self.schedule_draw)
        self.display.bind("<ButtonPress-1>", self.grab)
        self.display.bind("<B1-Motion>", lambda e: self.display.scan_dragto(e.x, e.y, gain=1)
                          if self.profile not in DESKTOPS | self.custom.keys() else None)
        self.display.bind("<ButtonPress-3>", lambda e: self.pointer(e, "right"))
        self.display.bind("<KeyPress>", self.keypress)
        self.display.bind("<FocusOut>", lambda _: self.gamepad.poll(False))
        self.log_area = tk.Frame(self.root, bg=SCREEN)
        self.log = tk.Text(self.log_area, borderwidth=0, background=SCREEN, fg="#dce6f2", padx=18, pady=15,
                           font=("Consolas", 10), wrap="word", state="disabled", width=1, height=1)
        bar = ttk.Scrollbar(self.log_area, command=self.log.yview)
        self.log.configure(yscrollcommand=bar.set)
        bar.pack(side="right", fill="y")
        self.log.pack(fill="both", expand=True)

    def activate(self, key):
        if self.closing:
            return
        if self.full:
            self.fullscreen()
        if key in self.guests:
            if key in self.hidden:
                self.manage("restore")
                return
            self.guest = self.guests[key]
            self.view("console")
        else:
            self.view(key)

    def select(self, profile):
        # A single click must not retarget input from the active running VM.
        if (self.session and self.view_name == "console" and profile != self.profile
                and profile not in self.tabs.order and not self.guests[profile].session):
            self.tabs.open(profile, activate=False)
            self.message.configure(text="Opened " + self.titles[profile] + " in another tab")
            return
        self.activate(profile)

    def launch(self, profile):
        self.activate(profile)
        if profile in self.guests and self.profile == profile:
            self.start()

    def close_tab(self, key=None):
        key = key or self.tabs.current
        if self.closing or key not in self.tabs.order or key == "start":
            return False
        guest = self.guests.get(key)
        if guest and guest.session and guest.state != "stopping":
            answer = messagebox.askyesnocancel(
                "Close " + self.titles[key], "Power off this virtual machine before closing its tab?\n\n"
                "Yes powers it off. No keeps it running in the Library. Cancel leaves the tab open.",
                default="cancel", parent=self.root)
            if answer is None:
                return False
            if answer:
                self.stop_guest(guest)
        if self.full:
            self.fullscreen()
        if guest:
            guest.restarting = False
        self.tabs.drop(key)
        return True

    def view(self, name):
        if name in ("console", "log") and self.profile in self.hidden:
            name = "start"
        self.gamepad.poll(False)
        self.view_name = name
        key = self.profile if name == "console" else name
        self.views["console"] = self.views[self.profile]
        self.tabs.open(key)
        self.root.title(f"{self.titles.get(key, 'Library')}  –  XSX Workstation")
        pages = {"start": self.start_page, "log": self.log_area, "home": self.home_area,
                 "monitor": self.recovery, "approved": self.approved, "console": self.display}
        for widget in pages.values():
            widget.grid_forget()
        if self.short:
            self.library.grid_forget()
        self.display.place_forget()
        self.root.focus_set()
        if self.full:
            self.display.place(x=0, y=0, relwidth=1, relheight=1)
        else:
            target = self.library if name == "library" else pages[name]
            target.grid(row=2, column=1, sticky="nsew")
        if name == "console":
            self.display.focus_set()
        if name == "monitor":
            if self.home.result:
                self.recovery.load_session(self.home.result["session"])
            else:
                self.recovery.refresh()
        if name == "log":
            self.log.configure(state="normal")
            self.log.delete("1.0", "end")
            self.log.insert("end", "".join(self.guest.log))
            self.log.see("end")
            self.log.configure(state="disabled")
        desktop = self.profile == "dashboard"
        custom = self.custom.get(self.profile)
        summary = ("Persistent UEFI guest" if custom else "WHP  /  Linux research guest" if desktop else "QEMU  /  Isolated temporary disk"
                   if self.profile in DESKTOPS else "UEFI  /  Signed research guest")
        self.profile_caption.configure(text=summary)
        self.tips.configure(text=(f"CD/DVD   {custom['iso'].name if custom['iso'] else 'Ejected'}\nPersistent disk"
                            if custom else "Arrows, D-pad or left stick\nEnter or A to open · B to return\nEsc to exit" if desktop else
                            "Temporary disk changes are discarded on power off." if self.profile in DESKTOPS else
                            "This guest finishes on a diagnostic screen."))
        _, cpu, disk = self.profiles[self.profile]
        memory = f"{custom['memory_mb']:,} MiB" if custom else MEMORY.get(self.profile, "1 GB")
        hardware = (cpu, memory, "Linux · WHP" if desktop else "UEFI",
                    disk, "Isolated" if desktop else "Disconnected", self.guest.timer, "—")
        for field, value in zip(self.fields.values(), hardware, strict=True):
            field.configure(text=value)
        self.update_state(self.state)

    def write_log(self, text, clear=False, *, guest=None):
        guest = guest or self.guest
        if clear:
            guest.log.clear()
        if text:
            guest.log.append(text.rstrip() + "\n")
        if guest is not self.guest:
            return
        self.log.configure(state="normal")
        if clear:
            self.log.delete("1.0", "end")
        if text:
            self.log.insert("end", guest.log[-1])
        if int(self.log.index("end-1c").split(".")[0]) > 3200:
            self.log.delete("1.0", "201.0")
        self.log.see("end")
        self.log.configure(state="disabled")

    def refresh_library(self):
        for p, vm in self.guests.items():
            if p not in self.entries:
                continue
            selected = self.profile == p and self.view_name in ("console", "log")
            color = BLUE if selected else INK
            symbol = "active" if vm.state == "running" else "pause" if vm.state == "paused" else "computer"
            self.entries[p].configure(fg=color, bg="#dbedff" if selected else "white",
                                      image=self.glyph(symbol, color if selected else MUTED))
            self.tabs.buttons[p].configure(image=self.glyph(symbol, BLUE, 16))
            self.start_page.table.set(p, "power", STATES[vm.state])
            self.start_page.table.item(p, image=self.glyph(symbol, BLUE, 18))
        self.start_page.sync()
        self.selection_info()

    def update_state(self, state):
        self.guest.state = state
        if state != "running":
            self.gamepad.poll(False)
        if state in ("off", "failed", "stopping"):
            self.guest.timer = "—"
            self.fields["Controller"].configure(text="—")
        self.fields["ACPI timer"].configure(text=self.guest.timer)
        online = state in ("running", "paused")
        paused = state == "paused"
        controls = self.view_name in ("console", "log") and not self.closing
        if not controls:
            self.resolution.configure(text="")
        title = STATES[state] if controls else self.titles.get(self.view_name, "Library")
        self.power_label.configure(text="●  " + title, fg={"running": "#147340", "paused": "#a26207",
                                   "failed": "#b23131"}.get(state, MUTED) if controls else BLUE)
        if self.profile == "dashboard":
            hint = "Live DX12 display" if online else "Starting Linux…" if state == "starting" else ""
        else:
            hint = self.verified or ("UEFI boot" if online or state == "starting" else "")
        if controls:
            hint = self.failure or (self.titles[self.profile] if self.view_name == "log" else hint)
        else:
            count = sum(vm.session is not None for vm in self.guests.values())
            hint = f"{count} active  /  {len(self.entries)+1} library entries"
        self.message.configure(text=hint.splitlines()[0][:70] if hint else "")
        enabled = {"on": not self.session, "pause": online, "off": online or state == "starting",
                   "restart": online, "fit": True, "full": True}
        self.update_capture()
        for key, allowed in enabled.items():
            self.buttons[key].configure(state="normal" if allowed and controls else "disabled")
        self.buttons["pause"].configure(text=" Resume" if paused else " Pause",
                                        image=self.glyph("on", "#14824a") if paused else self.glyph("pause", "#ab6905"))
        self.refresh_library()
        self.schedule_draw()

    def start(self):
        if self.session or self.closing or self.view_name not in ("console", "log"):
            return
        self.view("console")
        self.start_guest(self.guest)

    def start_guest(self, guest):
        guest.verified = guest.failure = ""
        guest.frame = None
        guest.timer = "Checking…" if guest.profile == "dashboard" else "—"
        self.write_log("Starting " + self.titles[guest.profile], True, guest=guest)
        try:
            guest.session = Session(guest.profile)
            guest.state = "starting"
        except OSError as exc:
            guest.failure = str(exc)
            guest.timer = "—"
            self.write_log(str(exc), guest=guest)
            guest.state = "failed"
        self.update_state(self.state)

    def pause(self):
        if self.view_name in ("console", "log") and self.session and self.state in ("paused", "running"):
            self.session.send("resume" if self.state == "paused" else "pause")

    def restart(self):
        if self.view_name in ("console", "log") and self.session and self.state in ("running", "paused"):
            self.guest.restarting = True
            self.stop_guest(self.guest)

    def stop(self):
        if self.view_name in ("console", "log"):
            if self.profile in self.custom and self.session and not messagebox.askokcancel(
                    "Power off virtual machine", "Power off immediately? Unsaved guest changes may be lost. "
                    "Use VM > Shut down guest for an orderly shutdown.", default="cancel", parent=self.root):
                return
            self.stop_guest(self.guest)

    def stop_guest(self, guest):
        if guest.session and guest.state != "stopping":
            active = guest.session
            active.send("stop")
            guest.state = "stopping"
            guest.timer = "—"
            self.update_state(self.state)

            def timeout():
                if guest.session is active and active.process.poll() is None:
                    active.process.terminate()

            self.root.after(45000 if guest.profile == "dashboard" else 10000, timeout)

    def poll_gamepad(self):
        active = (self.profile == "dashboard" and self.session is not None and self.state == "running"
                  and self.view_name == "console" and not self.closing and self.display.focus_get() is self.display)
        commands = self.gamepad.poll(active)
        if active:
            for command in commands:
                self.session.send(command)
            slot = self.gamepad.slot
            label = "Disconnected" if slot is None else f"XInput {slot + 1}"
        else:
            label = "Inactive" if self.profile == "dashboard" and self.state in ("running", "paused") else "—"
        field = self.fields["Controller"]
        if field["text"] != label:
            field.configure(text=label)

    def poll_guest(self, guest):
        for _ in range(48):
            if not guest.session:
                break
            try:
                kind, value = guest.session.events.get_nowait()
            except queue.Empty:
                break
            if kind == "exit":
                guest.session = guest.frame = None
                guest.verified = ""
                guest.timer = "—"
                if value and not guest.failure:
                    guest.failure = f"Guest exited with code {value}. See Boot log."
                    self.write_log(guest.failure, guest=guest)
                guest.state = "failed" if guest.failure else "off"
                self.update_state(self.state)
                if guest.restarting:
                    guest.restarting = False
                    if not guest.failure and not self.closing:
                        self.start_guest(guest)
                break
            if kind == "frame":
                guest.frame = value
                if guest is self.guest and self.view_name in ("console", "log"):
                    self.update_capture()
                    self.schedule_draw()
            elif kind == "state":
                if value != "stopped" and guest.state != "stopping":
                    guest.state = value
                    self.update_state(self.state)
            else:
                self.write_log(value, guest=guest)
                if kind == "verified":
                    guest.verified = value
                    self.update_state(self.state)
                elif kind == "error":
                    guest.failure = value
                elif (kind == "log" and guest.profile == "dashboard" and guest.state != "stopping"
                      and value.strip() == "ACPI_PM_READY"):
                    guest.timer = "3.58 MHz"
                    if guest is self.guest:
                        self.fields["ACPI timer"].configure(text=guest.timer)

    def poll(self):
        for guest in self.guests.values():
            if guest.session:
                self.poll_guest(guest)
        if self.closing and not any(g.session for g in self.guests.values()):
            self.finish()
            return
        self.poll_gamepad()
        self.poll_job = self.root.after(30, self.poll)

    def finish(self):
        if self.resize_job:
            self.root.after_cancel(self.resize_job)
        self.root.destroy()

    def close(self):
        if self.closing:
            return
        if any(g.session and g.profile in self.custom and g.state != "stopping" for g in self.guests.values()):
            if not messagebox.askokcancel("Exit Workstation", "Power off all running VMs and exit? "
                    "Unsaved guest changes may be lost. Cancel to shut down your guests first.",
                    default="cancel", parent=self.root):
                return
        self.closing = True
        self.home.close()
        self.recovery.close()
        for guest in self.guests.values():
            guest.restarting = False
            self.stop_guest(guest)
        if not any(g.session for g in self.guests.values()):
            self.root.after_cancel(self.poll_job)
            self.finish()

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
        if self.profile in DESKTOPS | self.custom.keys():
            self.pointer(event, "left")
            return
        self.display.scan_mark(event.x, event.y)

    def pointer(self, event, button):
        if (self.profile not in DESKTOPS | self.custom.keys() or self.view_name != "console" or self.state != "running"
                or not self.session or not self.frame or not self.photo):
            return
        bounds = self.display.bbox("guest")
        if not bounds:
            return
        x = int(self.display.canvasx(event.x)) - bounds[0]
        y = int(self.display.canvasy(event.y)) - bounds[1]
        w, h = self.photo.width(), self.photo.height()
        if 0 <= x < w and 0 <= y < h:
            self.display.focus_set()
            self.session.send(f"click {button} {x * 32767 // max(1, w-1)} {y * 32767 // max(1, h-1)}")

    def keypress(self, event):
        if self.full and event.keysym == "Escape":
            self.fullscreen()
            return "break"
        keys = DESKTOP_KEYS if self.profile == "dashboard" else KEYS
        if (self.profile in DESKTOPS | self.custom.keys() and self.view_name == "console" and self.session
                and self.state == "running" and not event.state & 0x4):
            symbol = event.keysym.lower()
            if (len(symbol) == 1 and symbol.isascii() and symbol.isalnum() or symbol in
                    {"backspace", "delete", *(f"f{n}" for n in range(1, 13))} and symbol != "f11"):
                self.session.send("key " + symbol)
                return "break"
        if self.view_name == "console" and event.keysym in keys and self.session and self.state == "running" and not event.state & 0x4:
            if self.profile == "dashboard" and event.keysym == "Escape":
                self.stop()
                return "break"
            self.session.send("key " + keys[event.keysym])
            return "break"

    def schedule_draw(self, _event=None):
        if not self.resize_job:
            self.resize_job = self.root.after(20, self.draw)

    def draw(self):
        self.resize_job = None
        if self.view_name != "console":
            return
        canvas = self.display
        w, h = canvas.winfo_width(), canvas.winfo_height()
        canvas.delete("all")
        if self.frame is None:
            self.photo = None
            self.resolution.configure(text="")
            canvas.configure(scrollregion=(0, 0, w, h))
            canvas.create_image(w//2, h//2-58, image=self.glyph("computer", "#7b90a5", 60))
            canvas.create_text(w//2, h//2, text=self.titles[self.profile], fill="white", font=("Segoe UI", 18, "bold"))
            info = {"off": "Power on to start this virtual machine.",
                    "starting": "Starting Linux…" if self.profile == "dashboard" else "Starting UEFI firmware…",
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
        canvas.create_image(width//2, height//2, image=self.photo, tags="guest")
        if self.state == "paused":
            canvas.create_rectangle(14, 14, 111, 46, fill="#ffe2a7", outline="")
            canvas.create_text(63, 30, text="Ⅱ   Paused", fill="#624312", font=("Segoe UI", 10, "bold"))
        self.resolution.configure(text=f"{iw} × {ih}    /    {ratio:.0%}    /    F11 full screen")

    def update_capture(self, _event=None):
        available = (self.home.pixels is not None if self.view_name == "home" else
                     self.frame is not None and self.view_name in ("console", "log"))
        self.buttons["capture"].configure(state="normal" if available else "disabled")

    def capture(self):
        if self.view_name not in ("console", "log", "home"):
            return
        reviewing = self.view_name == "home"
        frame = self.frame
        if reviewing:
            if self.home.pixels is None:
                return
            frame = Image.frombytes("RGB", (1280, 720), self.home.pixels)
        if frame is None:
            return
        path = filedialog.asksaveasfilename(parent=self.root, title="Save guest display", defaultextension=".png",
                   filetypes=[("PNG image", "*.png")],
                   initialfile=f"{'research' if reviewing else self.profile}-{datetime.now():%Y%m%d-%H%M%S}.png")
        if path:
            try:
                frame.save(path, format="PNG")
            except OSError as exc:
                messagebox.showerror("Capture failed", str(exc), parent=self.root)

    def monitor(self):
        self.activate("monitor")

    def diagnostics(self):
        try:
            subprocess.Popen(["cmd.exe", "/d", "/c", "xsx-hub.cmd", "--menu"], cwd=ROOT,
                             creationflags=subprocess.CREATE_NEW_CONSOLE)
        except OSError as exc:
            messagebox.showerror("Launch failed", str(exc), parent=self.root)

    def help(self):
        messagebox.showinfo("XSX Workstation",
            "Open a VM from Home, or double-click it in the Library to power on. Ctrl+W closes a tab. Ctrl+Tab switches tabs. Click the console to focus input. "
            "Press Ctrl+Alt to release input. F11 toggles full screen. In 1:1 view drag to pan.\n\n"
            "The signed kernels end on a diagnostic screen. Linux Dashboard uses arrows, Enter and B. "
            "With an XInput controller, release all controls first. Move with the D-pad or left stick. "
            "A opens an item and B returns.\n\n"
            "Xbox Home check runs a separate WHP guest, then compares its session with OSU1.zip. "
            "Open session shows the checked evidence. This does not start Xbox SystemOS.", parent=self.root)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--power-on", action="store_true")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--profile", choices=PROFILES)
    mode.add_argument("--view", choices=("start", "home", "monitor", "approved"))

    args = parser.parse_args()
    root = tk.Tk()
    workstation = Workstation(root)
    workstation.activate(args.profile or args.view or ("dashboard" if args.power_on else "start"))
    if args.power_on:
        root.after(100, workstation.start)
    root.mainloop()


if __name__ == "__main__":
    main()

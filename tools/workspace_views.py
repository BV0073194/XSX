"""Workstation tabs, VM library landing page and local project resources."""
import os
import tkinter as tk
from tkinter import ttk, messagebox

if not __package__:
    import sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from .vm_console import ROOT

INK, BLUE, EDGE, MUTED = "#22334a", "#0067ad", "#cbd4de", "#53677e"
STRIP = "#e4e9ef"
RESOURCES = ROOT / "Microsoft-approved"


class Tabs(tk.Frame):
    """Use real buttons for the tabs. Overflow stays accessible through the list."""
    def __init__(self, parent, labels, go, close, glyph, px):
        super().__init__(parent, bg=STRIP, height=px(39))
        self.pack_propagate(False)
        self.labels, self.go, self.close = labels, go, close
        self.order = ["start"]
        self.current = "start"
        self.items, self.buttons, self.crosses = {}, {}, {}
        self.px = px
        self.list_button = tk.Menubutton(self, text=" ▾ ", relief="flat", bd=0, bg=STRIP,
                                        fg=INK, font=("Segoe UI", 13))
        self.popup = tk.Menu(self.list_button, tearoff=False)
        self.list_button.configure(menu=self.popup)
        self.list_button.pack(side="right", fill="y", padx=3)
        self.library = tk.Button(self, text="Library", bg=STRIP, bd=0, padx=8,
                                 command=lambda: go("library"))
        for key, name in labels.items():
            self.add(key, name, glyph)
        self.bind("<Configure>", lambda _: self.arrange())

    def add(self, key, name, glyph):
        go, close = self.go, self.close
        if len(name) > 23:
            name = name[:21] + "…"
        item = tk.Frame(self, bg=STRIP)
        self.items[key] = item
        button = tk.Button(item, text="  " + name, image=glyph(key, BLUE, 16), compound="left",
                           relief="flat", bd=0, padx=9, pady=4, bg=STRIP, fg=INK,
                           activebackground="white", command=lambda k=key: go(k))
        button.pack(side="left", fill="y")
        self.buttons[key] = button
        if key != "start":
            cross = tk.Button(item, text="×", font=("Segoe UI", 12), fg=MUTED, bd=0, padx=5,
                              activebackground="#fbd5d5", activeforeground="#9d2626",
                              command=lambda k=key: close(k))
            cross.pack(side="right", fill="y")
            self.crosses[key] = cross
            for child in (button, cross, item):
                child.bind("<Button-2>", lambda e, k=key: close(k))
                child.bind("<Button-3>", lambda e, k=key: self.context(e, k))


    def context(self, event, key):
        menu = tk.Menu(self, tearoff=False)
        menu.add_command(label="Close tab", command=lambda: self.close(key))
        menu.add_command(label="Close other tabs", command=lambda: self.close_others(key))
        try:
            menu.tk_popup(event.x_root, event.y_root)
        finally:
            menu.destroy()

    def close_others(self, key):
        for name in list(self.order):
            if name not in (key, "start") and self.close(name) is False:
                break

    def open(self, key, *, activate=True):
        if key not in self.order and key != "library":
            self.order.append(key)
        if activate:
            self.current = key
        self.arrange()

    def drop(self, key):
        index = self.order.index(key)
        self.order.remove(key)
        self.items[key].pack_forget()
        if key == self.current:
            self.go(self.order[min(index, len(self.order) - 1)])
        else:
            self.arrange()

    def cycle(self, step):
        index = self.order.index(self.current) if self.current in self.order else 0
        self.go(self.order[(index + step) % len(self.order)])

    def arrange(self):
        if not self.popup.winfo_exists():
            return
        available = self.winfo_width() - self.list_button.winfo_reqwidth() - 12
        if self.library.winfo_manager():
            available -= self.library.winfo_reqwidth()
        visible = set()
        for key in dict.fromkeys([self.current, *self.order]):
            if key == "library":
                continue
            width = self.items[key].winfo_reqwidth() + 2
            if key == self.current or width <= available:
                visible.add(key)
                available -= width
        self.popup.delete(0, "end")
        for key in self.order:
            active = key == self.current
            self.popup.add_command(label=("✓  " if active else "    ") + self.labels[key],
                                   command=lambda k=key: self.go(k))
            item = self.items[key]
            item.pack_forget()
            bg = "white" if active else STRIP
            item.configure(bg=BLUE if active else STRIP)
            self.buttons[key].configure(bg=bg, fg=BLUE if active else INK)
            self.buttons[key].pack_configure(pady=(2, 0))
            if key in self.crosses:
                self.crosses[key].configure(bg=bg)
                self.crosses[key].pack_configure(pady=(2, 0))
            if key in visible:
                item.pack(side="left", fill="y", padx=(1, 0), pady=(3, 0))
        self.popup.add_separator()
        self.popup.add_command(label="Close tab    Ctrl+W", command=lambda: self.close(self.current),
                               state="normal" if self.current in self.crosses else "disabled")


class StartPage(tk.Frame):
    def __init__(self, parent, machines, go, launch, glyph, px, manage):
        super().__init__(parent, bg="white", padx=px(16), pady=px(10))
        self.columnconfigure(0, weight=1)
        self.rowconfigure(2, weight=1)
        header = tk.Frame(self, bg="white")
        header.grid(row=0, sticky="ew")
        tk.Label(header, bg="white", image=glyph("active", BLUE, 32), compound="left",
                 text="  XSX Workstation", fg=INK, font=("Segoe UI Semibold", 17)).pack(side="left")
        tk.Label(header, bg="white", text="Local virtual machines", fg=MUTED).pack(side="right")
        actions = tk.Frame(self, bg="white")
        actions.grid(row=1, sticky="ew", pady=(6, 9))
        self.manage = manage
        tk.Button(actions, text="＋  New VM", command=lambda: manage("new"), fg="white", bg=BLUE,
                  activebackground="#005595", activeforeground="white", bd=0, padx=12, pady=4).pack(side="left", padx=(0, 6))
        for title, key in (("Xbox Home check", "home"), ("Recovery monitor", "monitor"),
                           ("Microsoft materials", "approved")):
            ttk.Button(actions, text=title, command=lambda k=key: go(k)).pack(side="left", padx=(0, 6))
        style = ttk.Style(self)
        style.configure("VM.Treeview", rowheight=px(35), font=("Segoe UI", 10), foreground=INK)
        style.map("VM.Treeview", background=[("selected", "#d9ebfd")], foreground=[("selected", "#06497c")])
        self.table = ttk.Treeview(self, columns=("power", "cpu", "storage"), show="tree headings",
                                  height=1, style="VM.Treeview", selectmode="browse")
        self.table.grid(row=2, sticky="nsew")
        for key, label, width in (("#0", "Virtual machine", 178), ("power", "State", 102),
                                  ("cpu", "Processors", 100), ("storage", "Storage", 132)):
            self.table.heading(key, text=label, anchor="w")
            self.table.column(key, width=px(width), minwidth=60)
        bar = ttk.Scrollbar(self, command=self.table.yview)
        self.table.configure(yscrollcommand=bar.set)
        bar.grid(row=2, column=1, sticky="ns")
        for key, (name, cpu, disk) in machines.items():
            self.table.insert("", "end", iid=key, text="  " + name, values=("Powered off", cpu, disk),
                              image=glyph("computer", MUTED, 18))
        if machines:
            first = next(iter(machines))
            self.table.selection_set(first)
            self.table.focus(first)
        def selected():
            return self.table.focus()
        self.table.bind("<Double-Button-1>", lambda e: go(selected()) if self.table.identify_row(e.y) else None)
        self.table.bind("<Return>", lambda _: go(selected()) if selected() else None)
        bottom = tk.Frame(self, bg="white")
        bottom.grid(row=3, sticky="ew", pady=(9, 0))
        self.launch = ttk.Button(bottom, text="Power on", command=lambda: launch(selected()))
        self.launch.pack(side="right")
        self.open_tab = ttk.Button(bottom, text="Open tab", command=lambda: go(selected()))
        self.open_tab.pack(side="right", padx=6)
        self.table.bind("<<TreeviewSelect>>", lambda _: self.sync())
        self.edit = ttk.Button(bottom, text="CD/DVD…", command=lambda: manage("media", selected()))
        self.edit.pack(side="left")
        self.remove = ttk.Button(bottom, text="Remove", command=lambda: manage("remove", selected()))
        self.remove.pack(side="left", padx=5)
        self.delete = ttk.Button(bottom, text="Delete…", command=lambda: manage("delete", selected()))
        self.delete.pack(side="left", padx=(0, 5))
        ttk.Button(bottom, text="Restore…", command=lambda: manage("restore")).pack(side="left")
        self.sync()

    def sync(self):
        key = self.table.focus()
        for btn in (self.open_tab, self.launch):
            btn.state(["!disabled" if key else "disabled"])
        off = key and self.table.set(key, "power") in ("Powered off", "Failed")
        for button in (self.remove, self.delete):
            button.state(["!disabled" if off and key not in {"home", "dashboard"} else "disabled"])
        self.edit.state(["!disabled" if off and key.startswith("ws-") else "disabled"])
        if key:
            state = self.table.set(key, "power")
            self.launch.configure(text="Review" if key == "home" else "Power on" if off else "Show console")


def materials(parent):
    box = tk.Frame(parent, bg="white", padx=22, pady=14)
    tk.Label(box, text="Microsoft materials", bg="white", fg=INK, font=("Segoe UI Semibold", 16)).pack(anchor="w")
    note = tk.Label(box, text="Awaiting authorization. This folder is for local storage only. "
                    "Workstation never loads files from it automatically. Keep credentials and keys out.",
                    anchor="w", justify="left", fg=MUTED, bg="white", wraplength=510)
    note.pack(anchor="w", pady=(5, 14))
    box.bind("<Configure>", lambda e: note.configure(wraplength=max(160, e.width - 52)))
    def show(name):
        try:
            path = RESOURCES / name
            if name in ("materials", "providers"):
                path.mkdir(exist_ok=True)
            os.startfile(str(path))
        except OSError as exc:
            messagebox.showerror("Could not open project resource", str(exc), parent=parent)
    for name, label in (("materials", "Open materials folder"), ("providers", "Open providers folder"),
                        ("", "Open folder with ISO plan")):
        ttk.Button(box, text=label, command=lambda n=name: show(n)).pack(anchor="w", pady=3)
    return box

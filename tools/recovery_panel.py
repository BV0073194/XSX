"""Embedded, read-only viewer for saved recovery sessions."""
import subprocess
import sys
import tkinter as tk
from pathlib import Path
from tkinter import ttk

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from m28 import monitor
from . import check_home
from .home_view import AMBER, ERROR, INK, MUTED


def read_session(path):
    """Use a single validated snapshot for both display and filtering."""
    events = monitor.read_records(path)
    if events[-1]["kind"] != "session.end" or any(e["kind"] == "session.end" for e in events[:-1]):
        raise ValueError("Expected one final session.end record")
    if events[-1]["status"] == "PlatformUnavailable":
        check_home.check_session(events)
    return events


class RecoveryPanel(tk.Frame):
    def __init__(self, parent, *, open_home):
        super().__init__(parent, bg="#f5f7fa", padx=12, pady=6)
        self.path = None
        self.events = []
        self.columnconfigure(0, weight=1)
        self.rowconfigure(2, weight=1)

        header = tk.Frame(self, bg=self["bg"])
        header.grid(row=0, column=0, sticky="ew")
        self.refresh_button = ttk.Button(header, text="Refresh", command=self.refresh)
        self.refresh_button.pack(side="right")
        self.viewer_button = ttk.Button(header, text="Open M28…", command=self.open_viewer, state="disabled")
        self.viewer_button.pack(side="right", padx=6)
        self.home_button = ttk.Button(header, text="Home check", command=open_home)
        self.home_button.pack(side="right")
        tk.Label(header, text="Recovery monitor", fg=INK, bg=self["bg"],
                 font=("Segoe UI", 14, "bold")).pack(side="left")

        bar = tk.Frame(self, bg=self["bg"])
        bar.grid(row=1, column=0, sticky="ew", pady=5)
        tk.Label(bar, text="Subject or status", bg=self["bg"], fg=MUTED).pack(side="left")
        self.count = tk.Label(bar, text="0 events", bg=self["bg"], fg=MUTED)
        self.count.pack(side="right")
        self.query = tk.StringVar(self)
        entry = ttk.Entry(bar, textvariable=self.query, width=8)
        entry.pack(side="left", fill="x", expand=True, padx=8)
        entry.bind("<Escape>", lambda _: self.query.set(""))

        table = tk.Frame(self)
        table.grid(row=2, column=0, sticky="nsew")
        table.columnconfigure(0, weight=1)
        table.rowconfigure(0, weight=1)
        widths = {"Subject": 127, "Status": 165, "Reason": 138, "Event": 115}
        self.tree = ttk.Treeview(table, columns=tuple(widths), show="headings", height=3)
        for column, width in widths.items():
            self.tree.heading(column, text=column, anchor="w")
            self.tree.column(column, width=width, minwidth=width)
        vertical = ttk.Scrollbar(table, orient="vertical", command=self.tree.yview)
        horizontal = ttk.Scrollbar(table, orient="horizontal", command=self.tree.xview)
        self.tree.configure(yscrollcommand=vertical.set, xscrollcommand=horizontal.set)
        self.tree.grid(row=0, column=0, sticky="nsew")
        vertical.grid(row=0, column=1, sticky="ns")
        horizontal.grid(row=1, column=0, sticky="ew")
        self.status = tk.Label(self, anchor="w", width=1, text="No session loaded", fg=MUTED, bg=self["bg"])
        self.status.grid(row=3, column=0, sticky="ew", pady=(3, 0))
        self.trace = self.query.trace_add("write", self.apply_filter)

    def apply_filter(self, *_):
        term = self.query.get().strip().casefold()
        self.tree.delete(*self.tree.get_children())
        shown = 0
        for event in self.events:
            subject, status = event["subject"], event["status"]
            if term and term not in subject.casefold() and term not in status.casefold():
                continue
            self.tree.insert("", "end", values=(subject, status, event["reason"] or "—", event["kind"]))
            shown += 1
        self.count.configure(text=f"{shown} of {len(self.events)} events")

    def refresh(self):
        return self.load_session(monitor.find_latest_events())

    def load_session(self, path):
        self.path = None
        self.events = []
        self.viewer_button.state(["disabled"])
        try:
            path = Path(path).absolute()
            self.events = read_session(path)
        except FileNotFoundError:
            self.status.configure(text="No saved session found. Open Home check to run a live check.", fg=MUTED)
        except (OSError, ValueError) as exc:
            self.status.configure(text=f"Cannot read session. {exc}", fg=ERROR)
        else:
            self.path = path
            self.viewer_button.state(["!disabled"])
            outcome = self.events[-1]["status"]
            self.status.configure(text=f"Saved session    /    {path.parent.name}    /    {outcome}",
                                  fg=ERROR if outcome == "Failed" else AMBER)
        self.apply_filter()
        return self.path is not None

    def open_viewer(self):
        if self.path is None or not self.load_session(self.path):
            return
        try:
            subprocess.Popen([sys.executable, "-B", str(monitor.ROOT / "m28" / "monitor.py"),
                              str(self.path)], cwd=monitor.ROOT)
        except OSError as exc:
            self.status.configure(text=f"Could not open M28. {exc}", fg=ERROR)

    def close(self):
        if self.trace:
            self.query.trace_remove("write", self.trace)
            self.trace = None

"""Workstation machine library controls for locally supplied UEFI media."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from . import vm_library
from .vm_console import ROOT

IMAGE = ROOT / "build" / "XSX-Research-M11.iso"
ISO_COMMAND = ["wsl.exe", "-d", "Ubuntu", "--", "python3", "-B", "tools/research_iso.py"]


def hidden_profiles():
    try:
        data = json.loads((vm_library.LIBRARY_ROOT.parent / "hidden.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return set()
    return {p for p in data if isinstance(p, str)} if isinstance(data, list) else set()


def save_hidden(hidden, *, dry_run=False):
    path = vm_library.LIBRARY_ROOT.parent / "hidden.json"
    if path.is_symlink() or (path.exists() and not path.is_file()):
        raise ValueError("Invalid library settings file.")
    if not dry_run:
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False, mode="w", encoding="utf-8") as stream:
            temp = Path(stream.name)
            try:
                json.dump(sorted(hidden), stream)
                stream.close()
                temp.replace(path)
            finally:
                temp.unlink(missing_ok=True)


def apply(action, *args):
    action(*args, dry_run=True)
    return action(*args)


def disk_label(record):
    return f"{record['disk_gb']} GiB" + (" + ISO" if record["iso"] else "")


def dialog(root, title):
    win = tk.Toplevel(root)
    win.title(title)
    win.transient(root)
    win.resizable(False, False)
    win.grab_set()
    win.bind("<Escape>", lambda _: win.destroy())
    return win


def media_dialog(app, current=None):
    win = dialog(app.root, "CD/DVD settings" if current else "New virtual machine")
    panel = ttk.Frame(win, padding=14)
    panel.pack(fill="both", expand=True)
    panel.columnconfigure(1, weight=1)
    title = current["name"] if current else "New virtual machine"
    ttk.Label(panel, text=title, font=("Segoe UI Semibold", 14)).grid(
        row=0, columnspan=3, sticky="w", pady=(0, 5))
    name = tk.StringVar(win)
    image = tk.StringVar(win, str(current["iso"]) if current and current["iso"] else "")
    cpus = tk.StringVar(win, "8")
    memory = tk.StringVar(win, "16384")
    capacity = tk.StringVar(win, "128")
    if not current:
        ttk.Label(panel, text="Name").grid(row=1, column=0, sticky="w")
        entry = ttk.Entry(panel, textvariable=name)
        entry.grid(row=1, column=1, columnspan=2, sticky="ew", pady=4)
        entry.focus_set()

    def browse():
        path = filedialog.askopenfilename(parent=win, title="Choose a local x86-64 UEFI installer",
                                          filetypes=[("ISO images", "*.iso")])
        if path:
            image.set(path)
            if not name.get():
                name.set(Path(path).stem[:64])

    ttk.Label(panel, text="CD/DVD (ISO)").grid(row=2, column=0, sticky="w", padx=(0, 9))
    ttk.Entry(panel, textvariable=image, width=33).grid(row=2, column=1, sticky="ew", pady=4)
    ttk.Button(panel, text="Browse…", command=browse).grid(row=2, column=2, padx=(5, 0))
    media = ttk.Frame(panel)
    media.grid(row=3, column=1, columnspan=2, sticky="w", pady=(0, 5))
    if current:
        ttk.Button(media, text="Eject ISO", command=lambda: image.set("")).pack(side="left", padx=(0, 6))
    if IMAGE.is_file():
        ttk.Button(media, text="Use research ISO", command=lambda: image.set(str(IMAGE))).pack(side="left")
    if not current:
        for i, (text, var, lower, upper, stride) in enumerate((
                ("Processors", cpus, 1, 64, 1), ("RAM (MiB)", memory, 512, 262144, 512),
                ("Disk (GiB)", capacity, 1, 16384, 1)), 4):
            ttk.Label(panel, text=text).grid(row=i, column=0, sticky="w")
            ttk.Spinbox(panel, textvariable=var, from_=lower, to=upper, increment=stride, width=12).grid(
                row=i, column=1, sticky="w", pady=3)
    note = ("Eject the installer and save to boot from the installed system. The disk is persistent."
            if current else "PC hardware profile • x86-64 UEFI • offline. Disk space grows as used. "
            "Install your OS, then power off and eject the ISO for disk boot.")
    ttk.Label(panel, text=note, wraplength=410, foreground="#425e7c").grid(
        row=7, columnspan=3, sticky="w", pady=(8, 9))

    def submit():
        try:
            path = Path(image.get().strip()) if image.get().strip() else None
            if current:
                record = apply(vm_library.set_iso, current["id"], path)
            else:
                if not path:
                    raise ValueError("Choose an installer ISO.")
                if name.get().strip().casefold() in {label.casefold() for label in app.titles.values()}:
                    raise ValueError("Choose a unique VM name.")
                record = apply(vm_library.create_machine, name.get().strip(), path, int(cpus.get()),
                               int(memory.get()), int(capacity.get()))
        except (ValueError, OSError, subprocess.SubprocessError) as exc:
            messagebox.showerror(win.title(), str(exc), parent=win)
            return
        win.destroy()
        app.register(record)
        app.activate(record["id"])

    actions = ttk.Frame(panel)
    actions.grid(row=8, columnspan=3, sticky="e")
    ttk.Button(actions, text="Save" if current else "Create VM", command=submit).pack(side="left", padx=6)
    ttk.Button(actions, text="Cancel", command=win.destroy).pack(side="right")
    return win


def restore_dialog(app, defaults):
    choices = [(key, defaults[key][0]) for key in defaults if key in app.hidden]
    choices += [(m["id"], m["name"]) for m in vm_library.list_removed()]
    if not choices:
        messagebox.showinfo("Restore VM", "The removed list is empty.", parent=app.root)
        return
    win = dialog(app.root, "Restore VM to Library")
    panel = ttk.Frame(win, padding=15)
    panel.pack()
    pick = ttk.Combobox(panel, state="readonly", values=[name for _, name in choices], width=38)
    pick.pack()
    pick.current(0)

    def restore():
        key = choices[pick.current()][0]
        try:
            if key in defaults:
                apply(save_hidden, app.hidden - {key})
                app.hidden.discard(key)
                app.include_profile(key)
            else:
                app.register(apply(vm_library.restore_machine, key))
        except (OSError, ValueError) as exc:
            messagebox.showerror("Restore failed", str(exc), parent=win)
            return
        win.destroy()
        app.activate(key)
    ttk.Button(panel, text="Restore", command=restore).pack(anchor="e", pady=(10, 0))


def build_iso(app):
    if getattr(app, "building_iso", False):
        return
    app.building_iso = True
    app.message.configure(text="Checking the research ISO prerequisites…")

    def launch(preflight):
        try:
            child = subprocess.Popen(ISO_COMMAND + (["--dry-run"] if preflight else []), cwd=ROOT,
                                     creationflags=subprocess.CREATE_NO_WINDOW)
        except OSError as exc:
            app.building_iso = False
            messagebox.showerror("ISO build failed", str(exc), parent=app.root)
            return

        def poll():
            if child.poll() is None:
                app.root.after(250, poll)
            elif child.returncode:
                app.building_iso = False
                app.message.configure(text="Research ISO build failed")
                messagebox.showerror("ISO build failed", f"Exit {child.returncode}. Check WSL and the signed build.",
                                     parent=app.root)
            elif preflight:
                app.message.configure(text="Building and testing the research ISO…")
                launch(False)
            else:
                app.building_iso = False
                app.message.configure(text="Research ISO verified")
                messagebox.showinfo("Research ISO", f"M11 UEFI research image ready.\n{IMAGE}\n\n"
                                    "Select Use research ISO in New VM. This image contains no Xbox OS.", parent=app.root)
        poll()
    launch(True)

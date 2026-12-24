"""Read-only M28 media viewer, standalone VBI inspector and XVD comparisons."""
import argparse
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import zipfile
from datetime import datetime, timezone
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

if __package__:
    from . import boot_inventory, platform_report, system_vbi, vbi
else:
    import boot_inventory
    import platform_report
    import system_vbi
    import vbi

ROOT = Path(__file__).resolve().parents[1]
COLUMNS = ("Subject", "Integrity", "Signature", "CIK", "Decrypt", "Mount", "PE", "Reason")


def xsx_binary():
    cache = ROOT / "build" / "CMakeCache.txt"
    staged = cache.is_file() and "XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace")
    candidate = ROOT / "build" / "candidate" / "Release" / "xsx.exe"
    release = ROOT / "build" / "Release" / "xsx.exe"
    return (candidate if staged and candidate.is_file() else release if release.is_file()
            else candidate if candidate.is_file() else release)
REQUIRED_FIELDS = {"seq", "time", "kind", "subject", "status", "reason", "evidence"}
VALID = {
    "stage.state": ("MediaVerified", "HandoffAuthorized", "SignatureInvalid"),
    "entry.taken": ("EntryTaken",),
    "chain.state": ("Committed",),
    "platform.state": ("PUBLISHER_UNTRUSTED", "PLATFORM_UNAVAILABLE"),
    "media.integrity": ("MediaVerified", "IntegrityFailed"),
    "media.signature": ("SignatureUnchecked",),
    "media.cik": ("CikUnavailable", "CikUnwrapped"),
    "media.decrypt": ("DataDecrypted",),
    "media.mount": ("FsMounted",),
    "media.pe": ("PeFound",),
    "session.end": ("PlatformUnavailable", "Stopped", "Failed"),
    "control.test": ("Passed", "Failed"),
}
SYNTHETIC = ROOT / "scratch" / "m28" / "synthetic.jsonl"
SHA256_HEX = re.compile(r"[0-9a-fA-F]{64}")


def input_reason(path):
    if not path:
        return "no_odk"
    path = Path(path)
    try:
        if not path.is_file():
            return "missing_file"
        return "provider_unavailable" if path.stat().st_size == 32 else "invalid_length"
    except OSError:
        return "missing_file"


def validate_record(event, synthetic):
    if not isinstance(event, dict) or set(event) != REQUIRED_FIELDS:
        raise ValueError("Expected exactly seven event fields")
    if type(event["seq"]) is not int or event["seq"] < 1:
        raise ValueError("Invalid sequence number")
    if not isinstance(event["evidence"], dict):
        raise ValueError("Expected evidence object")
    if not all(isinstance(event[k], str) for k in ("time", "kind", "subject", "status", "reason")):
        raise ValueError("Expected string event fields")
    stamp = datetime.fromisoformat(event["time"].replace("Z", "+00:00"))
    if stamp.utcoffset() != timezone.utc.utcoffset(None):
        raise ValueError("Expected UTC timestamp")
    kind = event["kind"]
    if (kind == "control.test") != synthetic or event["status"] not in VALID.get(kind, ()):
        raise ValueError("Invalid event source, kind or status")
    if event["status"] == "CikUnavailable" and event["reason"] not in {
        "no_odk", "bad_wrap", "empty_cik", "invalid_length", "missing_file", "provider_unavailable"
    }:
        raise ValueError("Invalid CikUnavailable reason")


def read_records(path, synthetic=False):
    records = []
    seen = set()
    with path.open(encoding="utf-8-sig") as stream:
        for index, line in enumerate(stream, 1):
            event = json.loads(line)
            validate_record(event, synthetic)
            key = (event["subject"], event["kind"], event["status"])
            if event["seq"] != index or key in seen:
                raise ValueError(f"Invalid sequence or duplicate transition at line {index}")
            seen.add(key)
            records.append(event)
    if not records:
        raise ValueError(f"Empty events file: {path}")
    return records


def synthetic_rows():
    return read_records(SYNTHETIC, synthetic=True)


def run_once():
    sys.path.insert(0, str(ROOT))
    from m27.monitor import run

    folder = ROOT / "out" / "m28" / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    native = folder / "native"
    native.mkdir(parents=True)
    frames = platform_report.FrameCapture()
    result = run(native, lambda event: None, frames, threading.Event(), True)
    if result:
        raise SystemExit(result)
    source = native / "events.jsonl"
    events = read_records(source)
    if events[-1]["kind"] != "session.end" or events[-1]["status"] != "PlatformUnavailable":
        raise ValueError("Incomplete native inventory")
    frames.save(folder, events)
    pending = folder / "events.tmp"
    shutil.copyfile(source, pending)
    pending.replace(folder / "events.jsonl")
    print(folder)


def find_latest_events() -> Path:
    m28_logs = sorted((ROOT / "out" / "m28").glob("*/events.jsonl"))
    if m28_logs:
        return m28_logs[-1]
    m27_logs = sorted((ROOT / "out" / "m27").glob("*/events.jsonl"))
    if m27_logs:
        return m27_logs[-1]
    return ROOT / "out" / "m28" / "events.jsonl"


def signature_report(archive: Path, public_key: Path):
    """Run the existing verifier in the same Ubuntu environment as tools/check.ps1."""
    archive = archive.resolve(strict=True)
    public_key = public_key.resolve(strict=True)
    options = dict(cwd=ROOT, stdin=subprocess.DEVNULL, capture_output=True, timeout=300)
    command = [sys.executable]
    if os.name == "nt":
        options["creationflags"] = subprocess.CREATE_NO_WINDOW
        wsl = ["wsl.exe", "-d", "Ubuntu", "--exec"]

        def wsl_path(path):
            translation = subprocess.run([*wsl, "wslpath", "-a", str(path)], check=True, **options)
            return translation.stdout.decode("utf-8").rstrip("\r\n")

        archive, public_key = wsl_path(archive), wsl_path(public_key)
        command = [*wsl, "python3"]
    proc = subprocess.run([*command, "-B", "-m", "m28.signature_audit", archive,
                           "--public-key", public_key, "--include-digests"], **options)
    # The CLI also returns 1 for a complete report containing mismatches.
    if proc.returncode not in (0, 1) or not proc.stdout.strip():
        detail = proc.stderr.decode("utf-8", errors="replace").strip().splitlines()
        raise ValueError(detail[-1] if detail else f"Audit exited with code {proc.returncode}")
    report = json.loads(proc.stdout)
    headers = report["headers"]
    matched = list(headers.values()).count("Match")
    if (len(headers) != 46 or headers.keys() != report["sha256"].keys()
            or not set(headers.values()) <= {"Match", "Mismatch", "MissingSignature"}
            or not all(SHA256_HEX.fullmatch(value) for value in report["sha256"].values())
            or report["publisher_trusted"] is not False or not SHA256_HEX.fullmatch(report["cng_sha256"])
            or report["matched"] != matched or proc.returncode != int(matched != len(headers))):
        raise ValueError("Inconsistent signature report")
    return report


def apply_signatures(rows, digests, report):
    """Overlay only the real tab. Filenames alone cannot identify an update."""
    for subject, row in rows.items():
        name = subject.casefold()
        if name not in report["headers"]:
            row["Signature"] = "NotInArchive"
        elif subject not in digests:
            row["Signature"] = "NoDigest"
        elif digests[subject] != report["sha256"][name].lower():
            row["Signature"] = "SourceMismatch"
        else:
            row["Signature"] = report["headers"][name]


def load_rows(events_path: Path, *, digests=None):
    rows = {}
    if not events_path.is_file():
        return rows
    for line in events_path.read_text(encoding="utf-8-sig", errors="replace").splitlines():
        if not line.strip():
            continue
        ev = json.loads(line)
        if not REQUIRED_FIELDS.issubset(ev.keys()):
            continue
        kind = ev["kind"]
        subj = ev["subject"]
        status = ev["status"]
        reason = ev["reason"]
        if kind == "control.test" and events_path == SYNTHETIC:
            validate_record(ev, True)
            row = {c: "—" for c in COLUMNS}
            row.update(Subject=subj, Status=status, Reason=reason)
            rows[subj] = row
            continue
        if not kind.startswith("media."):
            continue
        row = rows.setdefault(subj, {c: "\u2014" for c in COLUMNS})
        row["Subject"] = subj
        if kind == "media.integrity":
            row["Integrity"] = status
            if digests is not None:
                digests.pop(subj, None)
                digest = ev["evidence"].get("sha256") if isinstance(ev["evidence"], dict) else None
                if isinstance(digest, str) and SHA256_HEX.fullmatch(digest):
                    digests[subj] = digest.lower()
        elif kind == "media.signature":
            row["Signature"] = status
        elif kind == "media.cik":
            row["CIK"] = f"{status}({reason})" if reason else status
        elif kind == "media.decrypt":
            row["Decrypt"] = status
        elif kind == "media.mount":
            row["Mount"] = status
        elif kind == "media.pe":
            row["PE"] = status
        if reason:
            row["Reason"] = reason
    return rows


def validate(events_path, synthetic=False):
    """Validate a JSONL file and return its count, or check one event dictionary."""
    if isinstance(events_path, dict):
        return validate_record(events_path, synthetic)
    path = Path(events_path)
    if not path.is_file():
        raise FileNotFoundError(f"Missing events file: {path}")
    seen = 0
    for idx, raw in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        if not raw.strip():
            continue
        ev = json.loads(raw)
        missing = REQUIRED_FIELDS - set(ev.keys())
        if missing:
            raise ValueError(f"Line {idx}: missing fields {sorted(missing)}")
        if ev["seq"] != idx:
            raise ValueError(f"Line {idx}: non-contiguous seq {ev['seq']}")
        if not isinstance(ev["evidence"], dict):
            raise ValueError(f"Line {idx}: evidence must be an object")
        seen += 1
    if seen == 0:
        raise ValueError(f"Empty events file: {path}")
    return seen


def _poll_result(window, responses, on_result):
    # A nested function referring to itself kept the finished Tk callbacks
    # alive until cyclic collection, which can run on an archive worker.
    try:
        result = responses.get_nowait()
    except queue.Empty:
        window.after(100, _poll_result, window, responses, on_result)
        return
    on_result(result)


def _background(window, work, on_result):
    """Keep archive I/O off the Tk thread and deliver results on the Tk thread."""
    responses = queue.Queue()

    def worker():
        try:
            responses.put(work())
        except Exception as exc:
            responses.put(exc)

    threading.Thread(target=worker, daemon=True).start()
    window.after(100, _poll_result, window, responses, on_result)


def show_vbi(parent, events_path, archive):
    selected = filedialog.askopenfilename(parent=parent, title="Select a standalone virtual boot image",
                                          filetypes=[("Virtual boot images", "*.vbi"), ("All files", "*")])
    if not selected:
        return
    path = Path(selected)
    window = tk.Toplevel(parent)
    window.title("XSX-VM  /  Standalone VBI")
    window.configure(bg="#09121c", padx=16, pady=12)
    window.transient(parent)
    tk.Label(window, text=path.name, anchor="w", bg="#09121c", fg="#87caff",
             font=("Segoe UI", 12, "bold"), wraplength=700).pack(fill="x")
    fields = ttk.Frame(window)
    fields.pack(fill="both", expand=True, pady=10)
    tree = ttk.Treeview(fields, columns=("Field", "Value"), show="headings", height=14)
    for column, width in (("Field", 190), ("Value", 550)):
        tree.heading(column, text=column, anchor="w")
        tree.column(column, width=width, anchor="w")
    scroll = ttk.Scrollbar(fields, command=tree.yview)
    tree.configure(yscrollcommand=scroll.set)
    scroll.pack(side="right", fill="y")
    tree.pack(side="left", fill="both", expand=True)
    status = tk.StringVar(master=window, value="Reading standalone image…")
    tk.Label(window, textvariable=status, anchor="w", justify="left", wraplength=700,
             bg="#09121c", fg="#f4f8ff", font=("Segoe UI", 10)).pack(fill="x", pady=(0, 10))

    def compare(report):
        button.state(["disabled"])
        status.set(f"Comparing this snapshot with the recovery session in {events_path.parent.name}…")

        def check_snapshot():
            if vbi.inspect(path) != report:
                raise ValueError("The selected image changed. Reopen it to inspect the new bytes.")
            return boot_inventory.compare_vbi(archive, read_records(events_path), report)

        def done(result):
            status.set(f"Comparison failed. {result}" if isinstance(result, Exception) else result)
            button.state(["!disabled"])

        _background(window, check_snapshot, done)

    def display(report):
        if isinstance(report, Exception):
            status.set(f"Inspection failed. {report}")
            return
        rows = [
            ("Research profile", report["profile"]),
            ("File size", f"{report['file_bytes']:,} bytes"),
            ("SHA-256", report["sha256"]),
            ("Minimum version", report["minimum_version"]),
            ("Header size", f"{report['header_bytes']:,} bytes"),
            ("Image size", f"{report['image_bytes']:,} bytes"),
            ("Physical base", report["base_physical_address"]),
            ("Virtual trampoline", report["trampoline_virtual_address"]),
            ("Data offset", report["data_offset"]),
            ("Flags", report["flags"]),
            ("Directory count", len(report["directories"])),
        ]
        for index, entry in enumerate(report["directories"]):
            rows.append((f"Directory {index}", f"Offset {entry['offset']:,}    Size {entry['size']:,} bytes"))
        for row in rows:
            tree.insert("", "end", values=row)
        status.set(report["scope"])
        button.configure(command=lambda: compare(report))
        button.state(["!disabled"])

    button = ttk.Button(window, text="Compare with system.xvd", state="disabled")
    button.pack(side="left")
    ttk.Button(window, text="Close", command=window.destroy).pack(side="right")
    window.bind("<Escape>", lambda event: window.destroy())
    _background(window, lambda: vbi.inspect(path), display)


def check_vm_services():
    """Run a new local WHP guest. No command, path or argument comes from recovery media."""
    binary = xsx_binary()
    if not binary.is_file():
        raise FileNotFoundError("Build the Release executable before checking VM services.")
    proc = subprocess.run([str(binary), "platform-services"], cwd=ROOT, stdin=subprocess.DEVNULL,
                          capture_output=True, timeout=45, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if proc.returncode:
        raise RuntimeError(f"WHP guest exited with code {proc.returncode}.")
    return platform_report.describe_services(proc.stdout)


def show_platform(parent, events_path, archive, *, system_provider: system_vbi.SystemUserDataProvider | None = None):
    summary, image = platform_report.read_view(events_path)
    dialog = tk.Toplevel(parent)
    dialog.title("XSX-VM  /  Platform evidence")
    dialog.configure(bg="#09121c", padx=16, pady=12)
    dialog.transient(parent)
    tk.Label(dialog, text=f"Research guest    /    {events_path.parent.name}", anchor="w",
             bg="#09121c", fg="#87caff", font=("Segoe UI", 12, "bold")).pack(fill="x")
    if image:
        preview = tk.Label(dialog, bg="#09121c")
        preview.image = tk.PhotoImage(master=dialog, data=image, format="PPM").subsample(2)
        preview.configure(image=preview.image)
        preview.pack(pady=(10, 0))
    tk.Label(dialog, text=summary, anchor="w", justify="left", wraplength=640,
             bg="#09121c", fg="#f4f8ff", font=("Segoe UI", 10)).pack(fill="x", pady=10)
    details = tk.StringVar(master=dialog)
    tk.Label(dialog, textvariable=details, anchor="w", justify="left", wraplength=640,
             bg="#09121c", fg="#a8c0d6", font=("Segoe UI", 10)).pack(fill="x")

    def run_check(work, progress, failure):
        for button in checks:
            button.state(["disabled"])
        details.set(progress)

        def done(result):
            details.set(f"{failure} {result}" if isinstance(result, Exception) else result)
            for button in checks:
                button.state(["!disabled"])

        _background(dialog, work, done)

    def check_media(access=False):
        scope = "all 46 recovery packages" if access else "host, system and updater packages"

        def check():
            events = read_records(events_path)
            if not access:
                return boot_inventory.summary(archive, events)
            result = system_vbi.inspect(archive, events, provider=system_provider)
            image_info = ""
            if result["status"] == "StructureInspected":
                report = result["vbi"]
                image_info = (f"Inspected VBI    {report['file_bytes']:,} bytes\n"
                              f"VBI SHA-256 {report['sha256']}\n")
            return (f"Matched {result['matched_packages']} recovery packages by size and SHA-256\n"
                    f"system.xvd    {result['user_data_bytes']:,} user-data bytes\n"
                    f"Package SHA-256 {result['sha256']}\n"
                    f"{result['status']}    {result['reason']}\n"
                    f"{image_info}Xbox execution remains unauthorized.")

        run_check(check, f"Comparing {scope} from {archive.name}…", "Boot media check failed.")

    check_button = ttk.Button(dialog, text="Check boot media", command=check_media)
    check_button.pack(side="left")
    access_button = ttk.Button(dialog, text="Check SystemOS access", command=lambda: check_media(access=True))
    access_button.pack(side="left", padx=(8, 0))
    services_button = ttk.Button(dialog, text="Check VM services", command=lambda: run_check(
        check_vm_services, "Starting a separate signed WHP research guest…", "VM service check failed."))
    services_button.pack(side="left", padx=(8, 0))
    checks = (check_button, access_button, services_button)
    ttk.Button(dialog, text="Inspect VBI…", command=lambda: show_vbi(dialog, events_path, archive)).pack(
        side="left", padx=8)
    ttk.Button(dialog, text="Close", command=dialog.destroy).pack(side="right")
    dialog.bind("<Escape>", lambda event: dialog.destroy())
    return dialog


def main(argv=None, *, system_provider: system_vbi.SystemUserDataProvider | None = None):
    """Allow a trusted application to supply its own authorized reader in process."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events", nargs="?", type=Path, help="JSONL file (default: latest native session)")
    parser.add_argument("--once", action="store_true", help="Capture native evidence without opening the viewer")
    parser.add_argument("--boot-media", action="store_true", help="Compare boot package headers to a recorded session")
    parser.add_argument("--vbi", type=Path, help="Inspect a standalone VBI as JSON. Add --boot-media to compare fields")
    parser.add_argument("--system-vbi", action="store_true",
                        help="Check read-only SystemOS user-data access for this recovery session")
    parser.add_argument("--public-key", type=Path, help="RSA-4096 public key for the viewer (CNG, PEM or DER)")
    parser.add_argument("--archive", type=Path, help="OSU ZIP for comparison (default: OSU1_ZipDrop/OSU1.zip)")
    args = parser.parse_args(argv)
    if args.once and (args.events or args.public_key or args.archive or args.boot_media or args.vbi or args.system_vbi):
        parser.error("--once captures native evidence only. Use viewer options separately.")
    if args.once:
        return run_once()
    archive = args.archive or ROOT / "OSU1_ZipDrop" / "OSU1.zip"
    public_key = args.public_key
    if args.boot_media or args.vbi or args.system_vbi:
        if public_key:
            parser.error("Use --public-key in the signature viewer separately.")
        if args.system_vbi and (args.vbi or args.boot_media):
            parser.error("Use --system-vbi separately from standalone image and boot-media comparisons.")
        if args.vbi and not args.boot_media and (args.events or args.archive):
            parser.error("Add --boot-media to compare a standalone image with a recovery session.")
        try:
            if args.system_vbi:
                events = read_records(args.events or find_latest_events())
                result = system_vbi.inspect(archive, events, provider=system_provider)
                print(json.dumps(result, indent=2))
                if result["status"] != "StructureInspected":
                    raise SystemExit(10 if result["status"] in ("ProviderUnavailable", "AccessDenied") else 2)
                return
            if args.vbi:
                report = vbi.inspect(args.vbi)
                if args.boot_media:
                    events = read_records(args.events or find_latest_events())
                    report["system_xvd_comparison"] = boot_inventory.compare_vbi(archive, events, report)
                print(json.dumps(report, indent=2))
            else:
                print(boot_inventory.summary(archive, read_records(args.events or find_latest_events())))
        except (ValueError, OSError, RuntimeError, zipfile.BadZipFile) as exc:
            parser.error(str(exc))
        return

    events_path = args.events or find_latest_events()
    synth_path = SYNTHETIC
    win = tk.Tk()
    win.title("XSX-VM  /  M28  /  Media Pipeline")
    win.configure(bg="#09121c", padx=14, pady=12)
    win.geometry("1120x520")

    style = ttk.Style()
    style.theme_use("clam")
    style.configure("Treeview", background="#122234", fieldbackground="#122234",
                    foreground="#f4f8ff", rowheight=26, font=("Consolas", 10))
    style.configure("Treeview.Heading", background="#1b3246", foreground="#87caff",
                    font=("Segoe UI", 10, "bold"))

    toolbar = ttk.Frame(win)
    toolbar.pack(fill="x", pady=(0, 8))
    ttk.Label(toolbar, text="Filter by Subject or Status").pack(side="left")
    query = tk.StringVar()
    ttk.Entry(toolbar, textvariable=query).pack(side="left", fill="x", expand=True, padx=8)

    trees = {}
    rows = {}
    status = tk.StringVar()

    def apply_filter(*_):
        term = query.get().strip().casefold()
        for tree, path in trees.items():
            tree.delete(*tree.get_children())
            for row in rows[path].values():
                searchable = {c: str(row[c]) for c in row if c != "Reason"}
                # CIK displays the reason in parentheses after the status.
                searchable["CIK"] = searchable["CIK"].partition("(")[0]
                if not term or any(term in value.casefold() for value in searchable.values()):
                    tree.insert("", "end", values=[row.get(c, "—") for c in tree["columns"]])

    def refresh():
        digests = {}
        for path in trees.values():
            rows[path] = load_rows(path, digests=digests if public_key and path == events_path else None)
        apply_filter()
        if public_key is None:
            status.set(f"Source: {events_path}   |   Synthetic: {synth_path}")
            return
        if events_path.resolve() == synth_path.resolve():
            status.set("Signature comparisons are unavailable for synthetic controls.")
            return

        status.set(f"Checking {archive.name} against {public_key.name} and the recorded XVD digests…")
        for button in buttons:
            button.state(["disabled"])

        def done(result):
            for button in buttons:
                button.state(["!disabled"])
            if isinstance(result, Exception):
                status.set(f"Signature audit failed. Showing recorded values. {result}")
                return
            apply_signatures(rows[events_path], digests, result)
            apply_filter()
            status.set(f"Header signatures checked against {public_key.name}. Publisher trust unverified. "
                       f"Key SHA-256 {result['cng_sha256']}\nSource: {events_path}   |   Archive: {archive}")

        _background(win, lambda: signature_report(archive, public_key), done)

    def choose_key():
        nonlocal public_key
        selected = filedialog.askopenfilename(parent=win, title="Select RSA-4096 public key (CNG, PEM or DER)")
        if selected:
            public_key = Path(selected)
            clear_button.pack(side="right")
            refresh()

    def clear_key():
        nonlocal public_key
        public_key = None
        clear_button.pack_forget()
        refresh()

    dashboard_process = None

    def launch_dashboard():
        nonlocal dashboard_process
        if dashboard_process and dashboard_process.poll() is None:
            status.set("The research-guest dashboard is already running.")
            return

        binary = xsx_binary()
        if not binary.is_file():
            status.set("Build the Release xsx target before launching the dashboard.")
            messagebox.showerror("Dashboard unavailable", status.get(), parent=win)
            return

        try:
            dashboard_process = subprocess.Popen(
                [str(binary), "dashboard"],
                cwd=ROOT,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
        except OSError as exc:
            status.set(f"Dashboard launch failed: {exc}")
            messagebox.showerror("Dashboard launch failed", str(exc), parent=win)
            return

        process = dashboard_process
        status.set("Original Linux research-guest dashboard started in a separate window.")

        def watch_process():
            nonlocal dashboard_process
            code = process.poll()
            if code is None:
                win.after(500, watch_process)
            elif dashboard_process is process and code:
                dashboard_process = None
                status.set(f"Dashboard exited with code {code}.")
                messagebox.showerror("Dashboard stopped", status.get(), parent=win)
            elif dashboard_process is process:
                dashboard_process = None
                status.set("Dashboard closed.")

        win.after(500, watch_process)

    def open_osu_archive():
        selected = filedialog.askopenfilename(
            parent=win,
            title="Open OSU ZIP for offline inspection",
            initialdir=archive.parent if archive.parent.is_dir() else ROOT,
            filetypes=(("Xbox OSU recovery ZIP", "*.zip"), ("ZIP files", "*.zip")),
        )
        if selected:
            show_platform(win, events_path, Path(selected), system_provider=system_provider)

    refresh_button = ttk.Button(toolbar, text="Refresh", command=refresh)
    key_button = ttk.Button(toolbar, text="Public key…", command=choose_key)
    clear_button = ttk.Button(toolbar, text="Clear key", command=clear_key)
    buttons = (refresh_button, key_button, clear_button)
    refresh_button.pack(side="right")
    key_button.pack(side="right", padx=8)
    ttk.Button(toolbar, text="Open OSU ZIP…", command=open_osu_archive).pack(side="right", padx=8)
    ttk.Button(toolbar, text="Boot dashboard", command=launch_dashboard).pack(side="right")
    ttk.Button(toolbar, text="Platform…", command=lambda: show_platform(
        win, events_path, archive, system_provider=system_provider)).pack(side="right")
    if public_key:
        clear_button.pack(side="right")
    nb = ttk.Notebook(win)
    nb.pack(fill="both", expand=True)

    for title, path in (("Real recovery.ntfs", events_path), ("Synthetic Controls", synth_path)):
        frame = tk.Frame(nb, bg="#09121c")
        nb.add(frame, text=title)
        columns = COLUMNS if path != synth_path else ("Subject", "Status", *COLUMNS[1:])
        tree = ttk.Treeview(frame, columns=columns, show="headings")
        for col in columns:
            tree.heading(col, text=col, anchor="w")
            tree.column(col, width=170 if col == "Signature" else 125, anchor="w")
        scroll = ttk.Scrollbar(frame, command=tree.yview)
        tree.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        tree.pack(side="left", fill="both", expand=True)
        trees[tree] = path

    query.trace_add("write", apply_filter)
    refresh()

    tk.Label(
        win,
        textvariable=status,
        wraplength=1060,
        justify="left",
        bg="#09121c",
        fg="#a8c0d6",
        anchor="w",
    ).pack(fill="x", pady=(8, 0))
    win.mainloop()


if __name__ == "__main__":
    main()

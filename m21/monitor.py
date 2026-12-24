"""Milestone 21. Display WHP events and guest pixels from one child process."""
from pathlib import Path
from queue import Queue, Empty
from datetime import datetime, timezone
import sys
import json
import subprocess
import threading
import time
import tkinter as tk
from tkinter import ttk

ROOT = Path(__file__).resolve().parents[1]
handoff = "--handoff" in sys.argv
dual = handoff or "--dual" in sys.argv
provider = dual or "--provider" in sys.argv
if dual:
    sys.path.insert(0, str(ROOT))
    from m26.diagnostics import probe
    comparison = sys.argv[sys.argv.index("--public-key")+1] if "--public-key" in sys.argv else None
OUT = ROOT / ("build/m27" if handoff else "build/m26" if dual else "build/m25" if provider else "build/m21")
OUT.mkdir(exist_ok=True, parents=True)
# Follow CMake's active build mode, falling back to Release before publish.
cache = ROOT / "build/CMakeCache.txt"
staged = ("XSX_STAGE:BOOL=ON" in cache.read_text(encoding="utf8", errors="replace").splitlines()
          if cache.is_file() else False)
candidate = ROOT / "build/candidate/Release/xsx.exe"
release = ROOT / "build/Release/xsx.exe"
EXE = (candidate if staged and candidate.is_file() else release if release.is_file()
       else candidate if candidate.is_file() else release)
bg, panel, pad = "#09121c", "#122234", "#1b3246"
ink, dim, mint, blue, amber, red = "#f4f8ff", "#a8c0d6", "#60ebc1", "#87caff", "#ffce80", "#ff9595"
win = tk.Tk()
win.title("XSX | Milestone 27 | Authenticated handoff" if handoff else "XSX | Milestone 26 | Authentication" if dual else "XSX | Milestone 25 | Research provider" if provider else "XSX-VM    /    21    /    Live compatibility")
win.configure(bg=bg, padx=20, pady=14)
win.resizable(False, False)
events = Queue(32)
child = action = last = frame = None
values, pages, tabs, cores, inventory, pins, m27_states = {}, {}, {}, {}, {}, {}, {}
entries = [set(), set(), set()]
style = ttk.Style()
style.theme_use("clam")
style.configure("Treeview", background=panel, fieldbackground=panel, foreground=ink,
                rowheight=26, font=("Consolas", 10), borderwidth=0)
style.configure("Treeview.Heading", background=pad, foreground=blue, font=("Segoe UI", 10, "bold"))
style.map("Treeview", background=[("selected", "#295573")])
style.map("Treeview.Heading", background=[("active", "#25445b")])


def label(parent, text, size=10, color=ink, bold=False, mono=False):
    return tk.Label(parent, text=text, anchor="w", bg=parent["bg"], fg=color, bd=0,
                    font=("Consolas" if mono else "Segoe UI", size, "bold" if bold else "normal"))


def button(parent, text, callback):
    return tk.Button(parent, text=text, command=callback, bg=pad, fg=ink, activebackground=mint,
                     activeforeground=bg, relief="flat", bd=0, padx=14, pady=6, cursor="hand2",
                     font=("Segoe UI", 10, "bold"))


def box(parent, title, x, y, width, height):
    pane = tk.Frame(parent, bg=panel, padx=15, pady=11)
    pane.place(x=x, y=y, width=width, height=height)
    label(pane, title, 10, dim, True).pack(fill="x", pady=(0, 8))
    return pane


def field(parent, key, size=11, mono=False, bold=False):
    widget = label(parent, "—", size, ink, bold, mono)
    widget.pack(fill="x", pady=2)
    values[key] = widget


def put(key, text, color=ink):
    values[key].configure(text=text, fg=color)


def table(parent, columns, widths, rows):
    tree = ttk.Treeview(parent, columns=columns, show="headings", height=rows)
    for name, width in zip(columns, widths):
        tree.heading(name, text=name, anchor="w")
        tree.column(name, width=width, anchor="w")
    scroll = ttk.Scrollbar(parent, orient="vertical", command=tree.yview)
    tree.configure(yscrollcommand=scroll.set)
    scroll.pack(side="right", fill="y")
    tree.pack(fill="both", expand=True)
    return tree


def show(name):
    pages[name].tkraise()
    for key, b in tabs.items():
        b.config(bg=mint if key == name else pad, fg=bg if key == name else dim)


head = tk.Frame(win, bg=bg)
head.pack(fill="x", pady=(0, 10))
label(head, "XSX-VM   /   27" if handoff else "XSX-VM   /   26" if dual else "XSX-VM   /   25" if provider else "XSX-VM   /   21", 12, mint, True).pack(side="left", padx=(0, 22))
label(head, "Authenticated handoff" if handoff else "Live authentication" if dual else "Research execution provider" if provider else "Platform compatibility", 19, ink, True).pack(side="left")
state = label(head, "STARTING", 11, amber, True)
state.pack(side="right")
nav = tk.Frame(win, bg=bg)
nav.pack(fill="x", pady=(0, 12))
area = tk.Frame(win, bg=bg, width=1120, height=564)
area.pack()
for name in ("Overview", "Hardware", "Processors", "Recovery", "Trace") + (("Authentication",) if dual else ()):
    pages[name] = tk.Frame(area, bg=bg)
    pages[name].place(x=0, y=0, relwidth=1, relheight=1)
    tabs[name] = button(nav, name, lambda n=name: show(n))
    tabs[name].pack(side="left", padx=(0, 6))
ram = ttk.Combobox(nav, values=("4 GiB", "8 GiB", "16 GiB"), width=8, state="readonly")
ram.current(0)
ram.pack(side="right", pady=3)
label(nav, "RAM on next restart", 10, dim).pack(side="right", padx=10)
if dual:
    lab = box(pages["Authentication"], "ED25519    /    SIGNED RESEARCH SSD", 0, 0, 1120, 190)
    for key in ("labcheck","kernelcheck","oscheck","servicecheck"):
        field(lab,key,11,True)
    rsa = box(pages["Authentication"], "RSA-4096 PSS    /    SEPARATE READ-ONLY RECOVERY PROBE", 0, 202, 1120, 205)
    for key in ("selftest","isolation","headers","failure"):
        field(rsa,key,11,True)
    policy = box(pages["Authentication"], "EXECUTION DECISION", 0, 419, 1120, 145)
    field(policy,"decision",12)
    if handoff:
        field(policy, "m27summary", 10, True)
    label(policy,"A supplied public key is for comparison only. Research keys cannot authorize Xbox execution.",11,dim).pack(fill="x")
view = pages["Overview"]
display = box(view, "01    /    GUEST DISPLAY     ·     SIGNED SYSTEM SERVICES", 0, 0, 670, 442)
screen = tk.Canvas(display, width=640, height=360, bg=bg, highlightthickness=0)
screen.pack()
field(display, "frame", 10)
sample = box(view, "02    /    EXECUTION SAMPLE", 0, 454, 670, 110)
field(sample, "rip", 11, True)
field(sample, "interrupts", 10, True)
chain = box(view, "03    /    ED25519 RESEARCH BOOT", 682, 0, 438, 152)
for i in range(3):
    field(chain, f"stage{i}", 11, True)
hw = box(view, "04    /    GUEST HARDWARE", 682, 164, 438, 182)
for key in ("memory", "pci", "ssd", "routes", "clock"):
    field(hw, key)
ready = box(view, "05    /    XBOX OS READINESS", 682, 358, 438, 206)
field(ready, "trees", 14, bold=True)
for key in ("pins", "trust", "exec", "availability"):
    field(ready, key)
devices = box(pages["Hardware"], "PCI BUS 00    /    GUEST CONFIGURATION READS", 0, 0, 1120, 170)
bus = table(devices, ("Address", "Function", "Class", "BAR 0"), (155, 410, 220, 225), 3)
details = box(pages["Hardware"], "MEMORY AND INTERRUPTS", 0, 182, 554, 382)
for key in ("bank", "limits", "backed", "acpi", "route", "msix", "ns", "queue", "ports", "boot"):
    field(details, key)
signers = box(pages["Hardware"], "BOOT MEASUREMENTS    /    SHA-256 PREFIXES", 566, 182, 554, 382)
for i, title in enumerate(("Kernel volume", "Second-stage OS", "System services")):
    label(signers, title, 11, mint, True).pack(fill="x", pady=(9, 0))
    field(signers, f"sha{i}", 10, True)
    field(signers, f"sign{i}", 10, True)
label(signers, "Lab PCI and storage profile   ·   direct WHP boot", 10, dim).pack(fill="x", pady=8)
cpu = box(pages["Processors"], "ROTATING WHP SAMPLES    /    ONE PROCESSOR PER FRAME", 0, 0, 1120, 322)
processors = table(cpu, ("VP", "Round", "RIP", "RSP", "RAX", "CR3", "CPUID.1", "APIC MSR", "TSC"),
                   (45, 90, 115, 115, 95, 95, 115, 125, 190), 8)
for i in range(8):
    processors.insert("", "end", iid=str(i), values=[i])
cpuinfo = box(pages["Processors"], "GUEST PROBES", 0, 334, 1120, 230)
for key in ("cpucount", "cpuirq", "utc", "timer"):
    field(cpuinfo, key, 11, True)
label(cpuinfo, "CPUID and APIC base are read by the guest. The host samples registers on return from the report stub.",
      10, dim).pack(anchor="w", pady=10)
media = box(pages["Recovery"], "READ-ONLY NTFS    /    SELECT A FILE TO INSPECT ITS DIGEST", 0, 0, 1120, 394)
files = table(media, ("XVD file", "Bytes", "Tree pages", "Integrity", "OSU1 pin", "Publisher"),
              (270, 165, 130, 130, 140, 200), 12)
summary = box(pages["Recovery"], "RECOVERY EVIDENCE", 0, 406, 1120, 158)
field(summary, "file", 10, True)
field(summary, "digest", 10, True)
field(summary, "reason", 10)
logbox = box(pages["Trace"], "LIVE TRACE    /    LAST 250 EVENTS", 0, 0, 1120, 564)
trace = tk.Text(logbox, font=("Consolas", 10), bg=bg, fg=blue, bd=0, padx=10, pady=8, state="disabled")
scroll = ttk.Scrollbar(logbox, command=trace.yview)
scroll.pack(side="right", fill="y")
trace.configure(yscrollcommand=scroll.set)
trace.pack(fill="both", expand=True)
foot = tk.Frame(win, bg=bg)
foot.pack(fill="x", pady=(12, 0))
note = label(foot, "Starting the research VM…", 10, dim)
note.pack(side="left")


def select_file(_=None):
    if files.selection():
        name = files.selection()[0]
        put("file", name, mint)
        put("digest", "SHA-256   " + inventory[name]["sha256"], blue)


files.bind("<<TreeviewSelect>>", select_file)


def stop(which):
    global action
    if not child:
        if which == "close":
            win.destroy()
        elif which == "restart":
            launch()
        return
    action = which
    state.config(text="STOPPING", fg=amber)
    try:
        child.stdin.write(b"q")
        child.stdin.flush()
    except OSError:
        pass


button(foot, "Shut down", lambda: stop("stop")).pack(side="right")
button(foot, "Restart", lambda: stop("restart")).pack(side="right", padx=10)


def consume(proc):
    if dual:
        worker = threading.Thread(target=probe,args=(EXE,OUT,comparison,events),daemon=True)
        worker.start()
    try:
        with (OUT / "execution.log").open("a", encoding="utf8") as f:
            f.write(time.strftime("\n%Y-%m-%d %H:%M:%S\n"))
            for raw in iter(proc.stdout.readline, b""):
                text = raw.decode(errors="replace").strip()
                data = None
                if text.startswith("FRAME "):
                    data = proc.stdout.read(1280 * 720 * 3)
                    if len(data) != 1280 * 720 * 3:
                        break
                events.put((text, data))
                if not text.startswith(("COMPAT ", "FRAME ", "TRACE ")) or int(text.split()[1]) % 50 == 0:
                    f.write(text + "\n")
                    f.flush()
    finally:
        proc.stdout.close()
        if dual:
            worker.join()
        events.put((proc.wait(), None))


def launch():
    global child, action, last
    action = last = None
    screen.delete("all")
    for t in (files, bus):
        t.delete(*t.get_children())
    for i in range(8):
        processors.item(str(i), values=[i])
    for collection in (*entries, pins, cores, inventory, m27_states):
        collection.clear()
    for item in values.values():
        item.config(text="—", fg=dim)
    if dual:
        put("availability","RSA-PSS   /   checking…",blue)
        put("selftest","Synthetic RSA-PSS control running",blue)
        put("headers","XVD comparison pending",blue)
    state.config(text="STARTING", fg=amber)
    note.config(text="Opening the virtual SSD…")
    try:
        child = subprocess.Popen([str(EXE), "m27-stream" if handoff else "m25-stream" if provider else "m21-stream", ram.get().split()[0]], cwd=ROOT,
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 creationflags=subprocess.CREATE_NO_WINDOW)
    except OSError as exc:
        state.config(text="FAILED", fg=red)
        note.config(text=str(exc)[:90])
        return
    threading.Thread(target=consume, args=(child,), daemon=True).start()


def record(line):
    bottom = trace.yview()[1] >= .99
    trace.config(state="normal")
    trace.insert("end", line + "\n")
    if int(trace.index("end-1c").split(".")[0]) > 251:
        trace.delete("1.0", "2.0")
    if bottom:
        trace.see("end")
    trace.config(state="disabled")


def render(text, data):
    global last, frame
    if not text:
        return
    tag, *v = text.split()
    if tag != "FRAME":
        record(text)
    if handoff and tag == "STATE":
        domain, comp, status, *detail = v
        m27_states[f"{domain}.{comp}"] = status
        extra = ("  " + " ".join(detail)) if detail else ""
        color = mint if status in ("HANDOFF_AUTHORIZED", "EXECUTION_ENTERED", "MEDIA_VERIFIED") else amber if status in ("KEY_UNAVAILABLE", "SIGNATURE_MATCHED", "PUBLISHER_UNTRUSTED", "PLATFORM_UNAVAILABLE") else red
        if domain == "RESEARCH" and comp in ("stage1", "stage2", "stage3"):
            idx = int(comp[-1]) - 1
            title = ("Kernel", "Research OS", "Services")[idx]
            put(f"stage{idx}", f"{title:<12}  {status}", color)
        if domain == "XBOX":
            xbox_line = "  |  ".join(f"{k.split('.')[1].upper()}={val}" for k, val in sorted(m27_states.items()) if k.startswith("XBOX."))
            put("m27summary", "XBOX: " + xbox_line, amber)
            if comp == "publisher":
                put("trust", f"{status} / {m27_states.get('XBOX.platform', 'PLATFORM_UNAVAILABLE')}", amber)
            if comp == "signature":
                put("availability", f"RSA-PSS   /   {status}{extra}", color)
        (OUT / "handoff.json").write_text(json.dumps({"states": m27_states, "xbox_authorized": False}, indent=2), encoding="utf8")
    if handoff and tag == "BOUND":
        idx = int(v[0]) - 1
        title = ("Kernel", "Research OS", "Services")[idx]
        put(f"stage{idx}", f"{title:<12}  verified    8/8", mint)
    if handoff and tag == "COMMITTED":
        put("labcheck", "Authenticated handoff complete   /   3 measured stages   /   24 processor entries", mint)
    if dual and tag == "VERIFY":
        key, status = v
        titles = {"selftest":"Synthetic RSA-PSS", "isolation":"Ed25519 key rejected by RSA importer",
                  "headers":"XVD headers", "failure":"Probe failed"}
        detail = {"UNCHECKED":"unchecked · no RSA key", "IMPORT_REJECTED":"key import rejected",
                  "MISMATCH":"signature mismatch", "COMPARISON_MATCH":"match · identity unverified"}
        color = mint if status=="PASS" else amber if status in ("UNCHECKED","COMPARISON_MATCH") else red
        put(key, titles[key]+"   /   "+detail.get(status,status), color)
        if key in ("headers","failure"):
            put("availability","RSA-PSS   /   "+detail.get(status,status),color)
    if dual and tag == "PROVIDER":
        put("labcheck","All three pinned SSD packages verified before entry", mint)
    if dual and tag == "DECISION":
        put("decision", "Xbox handoff blocked   /   exit 10   /   publisher trust unavailable" if v[0]=="10" else "Media verification stopped",amber)
    if provider and tag == "PROVIDER":
        for idx in range(3):
            put(f"stage{idx}", f"{idx+1}   SSD verified   /   waiting for entry", blue)
    if tag in ("ENTRY", "ENTER2", "ENTER3"):
        idx = ("ENTRY", "ENTER2", "ENTER3").index(tag)
        entries[idx].add(v[0])
        title = ("Kernel", "Research OS", "Services")[idx]
        n = len(entries[idx])
        if dual:
            put(("kernelcheck","oscheck","servicecheck")[idx], f"{title:<16}  {n}/8 processors at 0x{v[1]}",mint if n==8 else blue)
        if handoff:
            put(f"stage{idx}", f"{title:<12}  entering    {n}/8", blue)
        else:
            put(f"stage{idx}", f"{title:<12}  signed   {n}/8  0x{v[1]}" if provider else f"{idx+1}   {title:<13}  {n}/8    0x{v[1]}", mint if n == 8 else blue)
    elif tag == "IMAGE":
        put("sha0", "Image   " + v[0][:42] + "…", blue)
    elif tag == "ROOT":
        put("sign0", "Root    " + v[0][:42] + "…", dim)
    elif tag in ("SECOND", "THIRD"):
        idx = 1 if tag == "SECOND" else 2
        put(f"sha{idx}", "Image   " + v[0][:42] + "…", blue)
        put(f"sign{idx}", "Signer  " + v[1][:42] + "…", dim)
    elif tag == "RAM":
        put("bank", f"{v[0]} GiB configured   /   16 MiB low bank")
        put("limits", f"High bank   0x{v[1]} – 0x{int(v[2],16)-1:x}", blue)
        put("memory", f"{v[0]} GiB guest RAM    /    Demand paging", blue)
    elif tag == "DEVICE":
        desc = {"060000": "Host bridge", "010802": "NVMe lab controller", "030000": "Framebuffer"}
        bus.insert("", "end", values=(f"00:{int(v[0]):02x}.0", desc.get(v[1], "Unknown"), v[1], "0x"+v[2]))
    elif tag == "PCI":
        put("pci", f"{v[2]} PCI functions    /    {v[0]} config reads")
        put("ports", f"CF8 selects  {v[1]}    ·    CFC reads  {v[0]}")
    elif tag == "MSIX":
        put("msix", f"MSI-X   /   Vector {v[0]} → VP {v[1]}   /   SSD read")
    elif tag == "IOAPIC":
        put("routes", f"I/O APIC   ·   IRQ {v[2]} → {v[1]}    /    MSI-X tested", blue)
        put("route", f"RTC test   /   {v[0]} MMIO operations   /   Vector {v[1]}")
    elif tag == "NAMESPACE":
        put("ns", f"Namespace   {int(v[0])*int(v[1])>>20} MiB   /   Queue depth {v[2]}")
    elif tag == "BUS":
        put("queue", f"NVMe lab queue   /   {v[0]} completions")
        put("acpi", f"RSDP 0x{v[1]}   /   MADT 0x{v[2]}")
    elif tag == "BOOT":
        put("ssd", f"GPT SSD   /   Boot #{v[0]}   /   {int(v[1])>>30} GiB recovery")
        put("boot", f"Persistent boot #{v[0]}")
    elif tag == "TRACE":
        n, vp, stub, rip, rsp, rax, cr3, timer, ipis = v
        cores[n] = [vp, n, "0x"+rip, "0x"+rsp, "0x"+rax, "0x"+cr3]
        put("rip", f"VP {vp}    0x{stub} → 0x{rip}     /     services RX", mint)
        counts = f"Timer {int(timer):,}    ·    IPIs {int(ipis):,}    ·    Round {int(n):,}"
        put("interrupts", counts, blue)
        put("cpuirq", counts, blue)
    elif tag == "COMPAT":
        n, cpuid, msr, tsc, utc, elapsed, pages_high = v
        row = cores.pop(n)
        processors.item(row[0], values=row + ["0x"+cpuid, "0x"+msr, tsc])
        stamp = datetime.fromtimestamp(int(utc)/1000, timezone.utc).strftime("%H:%M:%S")
        put("clock", f"UTC {stamp}   /   Uptime {int(elapsed)//1000:,} s", dim)
        put("backed", f"Committed RAM   {16+2*int(pages_high)} MiB   /   2 MiB pages", mint)
        put("cpucount", f"{8*int(n):,} guest CPUID probes   /   {8*int(n):,} APIC MSR probes", mint)
        put("utc", f"Guest UTC {stamp}    /    Monotonic {elapsed} ms")
        put("timer", f"VP {row[0]}   timestamp counter   {tsc}")
    elif tag == "ITEM":
        name, size, pages_count, rc, digest = v
        inventory[name] = dict(bytes=int(size), pages=int(pages_count), tree_status=int(rc), sha256=digest)
    elif tag == "XVD":
        pins[v[0]] = v[3] == "1"
    elif tag == "DECISION":
        ok = v[0] == "10"
        put("pins", f"{sum(pins.values())} / 3 pinned digests matched", mint if ok else red)
        put("trust", "Exit 10   /   Publisher trust unprovisioned" if ok else "Recovery check failed", amber if ok else red)
        put("exec", "No Xbox OS entry observed", dim)
        if not dual: put("availability", "XVD signatures unchecked   /   no key" if provider else "Firmware compatibility unknown", dim)
        put("reason", "No authorized executable handoff. Tree and digest matches only establish stored data integrity.", amber)
        for name, item in sorted(inventory.items()):
            result = "Matched" if not item["tree_status"] else f"Status {item['tree_status']}"
            pin = ("Match" if pins[name] else "Mismatch") if name in pins else "—"
            files.insert("", "end", iid=name, values=(name, f"{item['bytes']:,}", f"{item['pages']:,}", result, pin, "Unchecked"))
        if inventory:
            files.selection_set("system.xvd" if "system.xvd" in inventory else next(iter(inventory)))
            select_file()
        report = dict(decision=int(v[0]), publisher="unprovisioned", executable="unavailable",
                      firmware="unknown", xbox_entry=False, pinned=pins, files=inventory)
        (OUT/"readiness.json").write_text(json.dumps(report, indent=2), encoding="utf8")
    elif tag == "OFFLINE":
        put("trees", "Recovery detached", amber)
    elif tag == "FRAME":
        n, total, passed, unsupported, failed, done = map(int, v)
        last = time.monotonic()
        frame = tk.PhotoImage(data=b"P6\n1280 720\n255\n"+data, format="PPM").subsample(2)
        screen.delete("all")
        screen.create_image(0, 0, image=frame, anchor="nw")
        put("frame", f"8 synchronized processors     /     Frame {n:,}     /     1280 × 720 at 50%", dim)
        if total or done:
            put("trees", f"{passed} / {total} XVD trees matched", red if failed else mint if done else amber)
        if not action:
            state.config(text="●  LIVE", fg=mint)
            note.config(text=f"Recovery    /    {failed} failed    ·    {unsupported} unsupported    /    Read-only")
    elif tag in ("STOP", "REJECT", "Failure"):
        note.config(text=text[:90], fg=red)


def poll():
    global child
    for _ in range(64):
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
                state.config(text="OFFLINE" if not text else f"EXIT {text}", fg=dim if not text else red)
            break
        render(text, data)
    if child and last and not action and time.monotonic()-last > 2:
        state.config(text="NO FRAMES", fg=amber)
    win.after(35, poll)


show("Overview")
win.protocol("WM_DELETE_WINDOW", lambda: stop("close"))
launch()
poll()
win.mainloop()

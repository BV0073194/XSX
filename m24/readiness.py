"""Collect a fresh recovery decision. No signature result grants execution."""
import hashlib
import json
import queue
import re
import subprocess
import sys
import threading
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/m24"
BUILD = ROOT / "build"
MEDIA = BUILD / "recovery.ntfs"
PACKAGES = ["updater.xvd", "ScarlettHost.xvd", "system.xvd"]


def evidence(code, log):
    matches = re.findall(
        r"Guest loaded \$SystemUpdate/([\w.-]+), record \d+, (\d+) bytes, extents=\d+\. SHA-256 ([\da-fA-F]{64})\s+"
        r"XVD hash tree matched (\d+) stored data pages\.", log)
    packages = [dict(name=n, bytes=int(b), sha256=h, pages=int(p)) for n,b,h,p in matches]
    expected = ("Eight WHP vCPUs executed the pinned lab page.",
                "WHP verified 9 demand reads and denied all writes and three header reads.",
                "Header signatures unchecked. No public key supplied.",
                "Staging verified. No trusted Xbox handoff available.",
                "[WAIT] Publisher trust unprovisioned. No Xbox executable authorized or entered.")
    if (code != 10 or [p["name"] for p in packages] != PACKAGES
            or not all(s in log for s in expected) or "[FAIL]" in log
            or re.search(r"Xbox OS kernel (authenticated|executing)", log)):
        raise RuntimeError(f"Unexpected staging result ({code}). Inspect recovery.log")
    return packages


def run(show):
    OUT.mkdir(exist_ok=True)
    target = OUT / "readiness.json"
    report = dict(started=datetime.now(timezone.utc).isoformat(), state="running", keys=[])
    cache = (BUILD / "CMakeCache.txt").read_text()
    candidate = BUILD / "candidate/Release/xsx.exe"
    release = BUILD / "Release/xsx.exe"
    app = (candidate if "XSX_STAGE:BOOL=ON" in cache and candidate.is_file()
           else release if release.is_file() else candidate if candidate.is_file() else release)
    signature_tool = BUILD / "Release/xvd_signature_test.exe"

    def save():
        temp = target.with_suffix(".tmp")
        temp.write_text(json.dumps(report, indent=2))
        temp.replace(target)

    def capture(name, *args):
        proc = subprocess.run(args, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=90, creationflags=subprocess.CREATE_NO_WINDOW)
        (OUT / name).write_bytes(proc.stdout)
        return proc.returncode, proc.stdout.decode(errors="replace")

    save()
    try:
        show("status", "Checking signature verifier")
        rc, log = capture("signature.log", signature_tool)
        if rc or "Mutated signature and header rejected" not in log:
            raise RuntimeError("Signature self-test failed")
        report["rsa_pss_self_test"] = "passed with synthetic data"
        show("signature", "Synthetic RSA-PSS test passed")
        for key in sorted(BUILD.glob("*/lab-kernel.pub")):
            show("status", f"Checking {key.parent.name} public key")
            rc, log = capture(key.parent.name+".log", app, "xbox-boot", MEDIA, "--public-key", key)
            report["keys"].append(dict(path=str(key.relative_to(ROOT)),
                                  sha256=hashlib.sha256(key.read_bytes()).hexdigest(), exit=rc))
            if rc != 9 or "Cannot import a 4096-bit CNG RSA public blob" not in log:
                raise RuntimeError("Unexpected comparison result for "+key.parent.name)
        show("keys", f'{len(report["keys"])} lab keys rejected by RSA importer')
        show("status", "Running read-only WHP recovery staging")
        rc, log = capture("recovery.log", app, "xbox-boot", MEDIA)
        report["exit"] = rc
        packages = evidence(rc, log)
        report.update(state="MissingTrustAnchor", packages=packages, header_signatures="unchecked",
                      xbox_entry=False, verified_reads=9)
        show("lab", "8 vCPUs ran the separate lab test")
        for p in packages:
            show(p["name"], f'{p["bytes"] / 1048576:,.1f} MiB     /     {p["pages"]:,} pages matched')
        show("reads", "9 verified reads   /   writes denied")
        show("headers", "Unchecked   /   no publisher key")
        show("handoff", "Blocked   /   no execution provider")
        show("status", "Stopped before Xbox OS entry    •    exit 10")
        return 10
    except Exception as exc:
        report.update(state="error", error=str(exc))
        show("status", str(exc))
        return 1
    finally:
        save()


def dashboard():
    import tkinter as tk
    root = tk.Tk()
    root.title("XSX | Milestone 24 | Xbox recovery")
    bg = "#0c151e"
    root.configure(bg=bg, padx=28, pady=22)
    rows = {}
    events = queue.Queue()

    def label(text, color, size):
        return tk.Label(root, text=text, bg=bg, fg=color, font=("Segoe UI",size), anchor="w")

    label("XSX    /    24       WHP RECOVERY", "#69e9ba", 13).grid(row=0,columnspan=2,sticky="w")
    label("Xbox OS handoff", "#ffffff", 24).grid(row=1,columnspan=2,sticky="w",pady=(4,14))
    fields = [("signature","Verifier"),("keys","Comparison keys"),("lab","Development guest"),
              *[(n,n) for n in PACKAGES],("reads","Storage isolation"),("headers","XVD header signatures"),
              ("handoff","Platform handoff")]
    for i,(k,name) in enumerate(fields,2):
        label(name,"#96afc4",12).grid(row=i,column=0,sticky="w",pady=5,padx=(0,36))
        rows[k]=label("Pending","#ffcb83" if i>=9 else "#e3f2fa",12)
        rows[k].grid(row=i,column=1,sticky="w")
    rows["status"]=label("Starting","#ffcb83",15)
    rows["status"].configure(width=54,wraplength=650,justify="left")
    rows["status"].grid(row=12,columnspan=2,pady=(18,0),sticky="w")
    label("Hash checks establish integrity only. No Xbox code runs in this probe.",
          "#96afc4",11).grid(row=13,columnspan=2,sticky="w",pady=8)

    def update():
        while not events.empty():
            k,v=events.get()
            rows[k].configure(text=v)
        root.after(100,update)
    threading.Thread(target=run,args=(lambda k,v:events.put((k,v)),)).start()
    update()
    root.mainloop()


if __name__ == "__main__":
    if "--headless" in sys.argv:
        sys.exit(run(lambda k,v:print(k,v,flush=True)))
    dashboard()

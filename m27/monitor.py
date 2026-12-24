"""M27 native WHP evidence viewer. Only the research boot may produce entry.taken."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import queue
import subprocess
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
STAGES = ("stage1", "stage2", "stage3")
RIPS = (0x11000, 0x100000, 0x130000)
NAMES = ("Kernel", "Research OS", "Services")


class Journal:
    def __init__(self, stream, publish):
        self.stream, self.publish = stream, publish
        self.last = {}
        self.vps = {stage: set() for stage in STAGES}
        self.items = {}
        self.pins = set()
        self.entered = []
        self.committed = False
        self.decision = False
        self.seq = 0

    def event(self, kind, subject, status, reason="", **evidence):
        key = (kind, subject)
        if self.last.get(key) == (status, reason):
            return
        self.last[key] = (status, reason)
        self.seq += 1
        row = dict(seq=self.seq, time=datetime.now(timezone.utc).isoformat(), kind=kind,
                   subject=subject, status=status, reason=reason, evidence=evidence)
        self.stream.write(json.dumps(row)+"\n")
        self.stream.flush()
        self.publish(row)

    def accept(self, text):
        tag, *v = text.split()
        if tag in ("ENTRY", "ENTER2", "ENTER3"):
            i = ("ENTRY", "ENTER2", "ENTER3").index(tag)
            vp = int(v[0])
            stage = STAGES[i]
            if (vp not in range(8) or vp in self.vps[stage] or int(v[1],16) != RIPS[i]
                    or self.last.get(("stage.state",stage)) != ("HandoffAuthorized","")):
                raise ValueError("invalid processor entry")
            self.vps[stage].add(vp)
        elif tag == "M27":
            stage, state, address = v
            i = STAGES.index(stage)
            previous = self.last.get(("stage.state",stage))
            if state == "EntryTaken":
                if (len(self.entered) != i or self.vps[stage] != set(range(8))
                        or int(address,16) != RIPS[i]):
                    raise ValueError("incomplete processor evidence")
                self.entered.append(stage)
                self.event("entry.taken",stage,state,rip="0x"+address,vps=sorted(self.vps[stage]))
            elif state == "SignatureInvalid":
                self.event("stage.state",stage,state)
                raise ValueError("chain rejected")
            elif (state == "MediaVerified" and previous is None) or (
                    state == "HandoffAuthorized" and previous == ("MediaVerified","")
                    and len(self.entered)==i):
                self.event("stage.state",stage,state)
            else:
                raise ValueError("invalid stage transition")
        elif tag == "COMMITTED":
            if self.entered != list(STAGES):
                raise ValueError("premature commit")
            self.committed = True
            self.event("chain.state","research","Committed")
        elif tag == "STATE" and v[0]=="XBOX":
            self.event("platform.state",v[1],v[2],v[3])
        elif tag == "ITEM":
            name, size, pages, rc, digest = v
            if name in self.items or len(bytes.fromhex(digest))!=32:
                raise ValueError("invalid inventory")
            ok = int(rc)==0 and int(pages)>0
            self.items[name] = (ok,digest,int(pages))
            self.event("media.integrity",name,"MediaVerified" if ok else "IntegrityFailed",
                       "" if ok else "tree_check",pages=int(pages),bytes=int(size),sha256=digest)
            self.event("media.signature",name,"SignatureUnchecked","no_publisher_key",severity="warning")
            self.event("media.cik",name,"CikUnavailable","no_odk")
        elif tag == "XVD":
            name, pages, digest, match = v
            if match=="1" and self.items.get(name)==(True,digest,int(pages)):
                self.pins.add(name)
        elif tag == "DECISION":
            self.decision = True
        elif tag in ("REJECT","Failure","STOP","OFFLINE"):
            raise ValueError(text)

    def finish(self, frame):
        count, verified, unsupported, failed, done = frame
        if not (self.committed and self.decision and done and count==verified==len(self.items)==46
                and not unsupported and not failed and all(x[0] for x in self.items.values())
                and self.pins=={"updater.xvd","ScarlettHost.xvd","system.xvd"}
                and self.last.get(("platform.state","platform"))==("PLATFORM_UNAVAILABLE","services_absent")):
            raise ValueError("incomplete handoff or inventory")
        self.event("session.end","xbox","PlatformUnavailable","services_absent",verified=verified)


def run(directory, publish, frames, stop, once):
    cache = ROOT/"build/CMakeCache.txt"
    staged = cache.is_file() and "XSX_STAGE:BOOL=ON" in cache.read_text()
    candidate = ROOT/"build/candidate/Release/xsx.exe"
    release = ROOT/"build/Release/xsx.exe"
    app = (candidate if staged and candidate.is_file() else release if release.is_file()
           else candidate if candidate.is_file() else release)
    proc = None
    with (directory/"events.jsonl").open("x",encoding="utf8") as stream:
        log = Journal(stream,publish)
        try:
            proc = subprocess.Popen([app,"m27-stream","4"],cwd=ROOT,stdin=-1,stdout=-1,stderr=-2,
                                    creationflags=subprocess.CREATE_NO_WINDOW)
            complete = False
            for raw in proc.stdout:
                if stop.is_set():
                    break
                line = raw.decode(errors="replace").strip()
                if not line:
                    continue
                if not line.startswith("FRAME "):
                    log.accept(line)
                    continue
                pixels = proc.stdout.read(1280*720*3)
                if len(pixels)!=1280*720*3:
                    raise ValueError("short frame")
                n,*state = map(int,line.split()[1:])
                if not frames.full():
                    frames.put((n,pixels))
                if state[-1] and not complete:
                    log.finish(state)
                    complete = True
                    if once:
                        break
            if not stop.is_set() and not (once and complete):
                raise ValueError("unexpected stream termination")
            if not complete:
                log.event("session.end","xbox","Stopped","closed")
            return 0 if complete else 1
        except Exception as exc:
            log.event("session.end","xbox","Failed",str(exc))
            return 1
        finally:
            if proc:
                try:
                    proc.communicate(b"q",timeout=8)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


def dashboard(directory):
    import tkinter as tk
    from tkinter import ttk
    root = tk.Tk()
    root.title("XSX | M27 | Native WHP")
    bg = "#0c1622"
    root.configure(bg=bg,padx=18,pady=14)
    def label(parent,text,color="#cee0ec",size=11):
        obj=tk.Label(parent,text=text,font=("Segoe UI",size),fg=color,bg=bg,anchor="w",justify="left")
        obj.pack(fill="x",pady=4)
        return obj
    label(root,"XSX    /    27       Native WHP     ·     Research handoff", "#68e4c0",17)
    tabs=ttk.Notebook(root)
    tabs.pack()
    main=tk.Frame(tabs,bg=bg)
    media=tk.Frame(tabs,bg=bg)
    tabs.add(main,text="  Execution  ")
    tabs.add(media,text="  Media  ")
    canvas=tk.Canvas(main,width=640,height=360,highlightthickness=0,bg="black")
    canvas.pack(side="left",padx=10,pady=12)
    panel=tk.Frame(main,bg=bg,width=385,height=370)
    panel.pack(side="left",padx=12)
    panel.pack_propagate(False)
    label(panel,"RESEARCH    /    ED25519","#82c9fa")
    stages={s:label(panel,n+"   ·   pending") for s,n in zip(STAGES,NAMES)}
    label(panel,"XBOX RECOVERY    /    CIPHERTEXT","#82c9fa")
    count=label(panel,"Waiting for inventory")
    system=label(panel,"system.xvd   ·   pending","#ffcf80")
    verdict=label(panel,"Waiting for platform decision","#ffcf80")
    columns=("XVD","Integrity","Signature","CIK","Reason")
    tree=ttk.Treeview(media,columns=columns,show="headings",height=16)
    for k,w in zip(columns,[240,165,205,180,125]):
        tree.heading(k,text=k)
        tree.column(k,width=w)
    scroll=ttk.Scrollbar(media,command=tree.yview)
    scroll.pack(side="right",fill="y")
    tree.configure(yscrollcommand=scroll.set)
    tree.pack(fill="both",expand=True)
    footer=label(root,"Opening SSD…")
    messages,frames,stop=queue.Queue(),queue.Queue(1),threading.Event()
    rows={}
    def poll():
        while not messages.empty():
            e=messages.get()
            k,s,v=e["kind"],e["subject"],e["status"]
            if k in ("entry.taken","stage.state"):
                text=NAMES[STAGES.index(s)]+"    "+v
                if k=="entry.taken":
                    text+=f"    {len(e['evidence']['vps'])}/8    "+e["evidence"]["rip"]
                stages[s].configure(text=text)
            if k.startswith("media."):
                if s not in rows:
                    rows[s]=[s,"—","—","—","—"]
                    tree.insert("","end",iid=s)
                row=rows[s]
                row[columns.index({"media.integrity":"Integrity","media.signature":"Signature","media.cik":"CIK"}[k])]=v
                if k=="media.cik":
                    row[4]=e["reason"]
                tree.item(s,values=row)
                count.configure(text=f"{sum(r[1]=='MediaVerified' for r in rows.values())}/{len(rows)} ciphertext trees verified")
                if s=="system.xvd":
                    system.configure(text=f"{s}   {row[1]}\n{row[2]}\n{row[3]}({row[4]})")
            if k=="session.end":
                verdict.configure(text=v+"   /   "+e["reason"],wraplength=370)
        if not frames.empty():
            n,pixels=frames.get()
            canvas.image=tk.PhotoImage(data=b"P6\n1280 720\n255\n"+pixels,format="PPM").subsample(2)
            canvas.delete("all")
            canvas.create_image(0,0,image=canvas.image,anchor="nw")
            footer.configure(text=f"Research framebuffer   /   {n:,}     ·     {directory.name}")
        root.after(50,poll)
    worker=threading.Thread(target=run,args=(directory,messages.put,frames,stop,False))
    worker.start()
    root.protocol("WM_DELETE_WINDOW",lambda:(stop.set(),root.destroy()))
    poll()
    root.mainloop()


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--live",action="store_true")
    parser.add_argument("--once",action="store_true")
    args=parser.parse_args()
    folder=ROOT/"out/m27"/datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    folder.mkdir(parents=True)
    print(folder,flush=True)
    if args.once:
        raise SystemExit(run(folder,lambda e:None,queue.Queue(1),threading.Event(),True))
    dashboard(folder)

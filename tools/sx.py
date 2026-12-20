#!/usr/bin/env python3
"""Host CLI. Subcommands: stage, serve, run, collect, status."""
import argparse, hashlib, json, pathlib, socket, sys, time

ROOT = pathlib.Path(__file__).resolve().parents[1]
LOG = ROOT / "logs" / "attempts.jsonl"
LOCALSTATE = (r"Q:\Users\UserMgr0\AppData\Local\Packages"
              r"\27878ConstantineTarasenko.458004FD2C47C_c8b3w9r5va522\LocalState")

def sha(p: pathlib.Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()

def log(rec: dict) -> None:
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with LOG.open("a") as f:
        f.write(json.dumps(rec) + "\n")

def cmd_stage(a) -> int:
    files = ["gamescript_autosave.txt", "stage2.bin", "run.exe"]
    for f in files:
        p = ROOT / f
        print(f"{'ok  ' if p.exists() else 'MISS'} {f}")
    if a.dry_run:
        print(f"target: {LOCALSTATE}"); return 0
    dest = pathlib.Path(LOCALSTATE)
    if not dest.exists():
        print(f"LocalState not reachable: {dest}", file=sys.stderr); return 1
    for f in files:
        src = ROOT / f
        if src.exists():
            (dest / f).write_bytes(src.read_bytes())
            print(f"copied {f}")
    return 0

def cmd_serve(a) -> int:
    for f in ("stage2.bin", "run.exe"):
        p = ROOT / f
        if p.exists():
            print(f"{f} sha256={sha(p)}")
        else:
            print(f"MISS {f}", file=sys.stderr); return 1
    print("serve not implemented yet - see spec s5"); return 0

def cmd_run(a) -> int:
    print("start listener: ncat -lvnp 7070")
    print("then: Game Script -> Show Code Run window -> Run code once")
    return 0

def cmd_collect(a) -> int:
    if not LOG.exists():
        print("no attempts logged"); return 0
    print(LOG.read_text()); return 0

def cmd_status(a) -> int:
    print(f"root={ROOT}")
    print(f"attempts={sum(1 for _ in LOG.open()) if LOG.exists() else 0}")
    return 0

def main() -> int:
    ap = argparse.ArgumentParser(prog="sx")
    ap.add_argument("--dry-run", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("stage"); p.add_argument("route", choices=["A", "B"]); p.set_defaults(fn=cmd_stage)
    sub.add_parser("serve").set_defaults(fn=cmd_serve)
    sub.add_parser("run").set_defaults(fn=cmd_run)
    sub.add_parser("collect").set_defaults(fn=cmd_collect)
    sub.add_parser("status").set_defaults(fn=cmd_status)
    a = ap.parse_args()
    return a.fn(a)

if __name__ == "__main__":
    raise SystemExit(main())
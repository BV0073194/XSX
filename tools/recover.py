#!/usr/bin/env python3
"""Cold-cycle recovery: listener teardown, failed-attempt ledger entry, console instructions."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LOG = ROOT / "logs" / "attempts.jsonl"
PORTS = (7070, 8080)
ALLOWED_LISTENERS = {"ncat.exe", "nc.exe", "payload_server_win_x64.exe"}
ALLOWED_SCRIPT_HOSTS = {"python.exe", "pythonw.exe", "pwsh.exe", "powershell.exe"}


def iso_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def next_attempt_number() -> int:
    highest = 0
    if LOG.is_file():
        try:
            for line in LOG.read_text(encoding="utf-8", errors="replace").splitlines():
                if not line.strip():
                    continue
                try:
                    row = json.loads(line)
                except ValueError:
                    continue
                attempt = row.get("attempt_n") if isinstance(row, dict) else None
                if type(attempt) is int and attempt > highest:
                    highest = attempt
        except OSError:
            pass
    return highest + 1


def append_log(record: dict) -> None:
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with LOG.open("a", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(record) + "\n")


def _command_output(argv):
    try:
        return subprocess.run(argv, capture_output=True, text=True, errors="replace",
                              timeout=10, check=False)
    except (OSError, subprocess.SubprocessError):
        return None


def _windows_listeners():
    result = _command_output(["netstat", "-ano"])
    if result is None or result.returncode != 0:
        return []
    found = {}
    pattern = re.compile(
        r"^\s*TCP\s+\S+:(\d+)\s+\S+\s+(\S+)\s+(\d+)\s*$", re.IGNORECASE)
    for line in result.stdout.splitlines():
        match = pattern.match(line)
        if not match or match.group(2).upper() != "LISTENING":
            continue
        port, pid = int(match.group(1)), int(match.group(3))
        if port in PORTS and pid > 0:
            found.setdefault(pid, set()).add(port)
    return found


def _process_name(pid: int):
    result = _command_output(["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"])
    if result is None or result.returncode != 0:
        return None
    for line in result.stdout.splitlines():
        line = line.strip()
        if not line or line.startswith("INFO:"):
            continue
        if line.startswith('"'):
            name = line.split('"')[1]
        else:
            name = line.split(",")[0].strip()
        if name:
            return name
    return None


def _process_command_line(pid: int):
    script = f"(Get-CimInstance Win32_Process -Filter 'ProcessId={pid}').CommandLine"
    result = _command_output(["powershell.exe", "-NoProfile", "-Command", script])
    if result is None or result.returncode != 0:
        return ""
    return result.stdout.strip()


def teardown_listeners(*, dry_run: bool):
    if os.name != "nt":
        print("listener teardown: this host is not Windows; stop ncat/payload_server manually")
        return []
    listeners = _windows_listeners()
    if not listeners:
        print(f"listener teardown: no LISTENING process on ports {PORTS[0]}/{PORTS[1]}")
        return []
    stopped = []
    for pid, ports in sorted(listeners.items()):
        if pid == os.getpid():
            continue
        image = _process_name(pid)
        name = Path(image).name.lower() if image else ""
        if name in ALLOWED_SCRIPT_HOSTS:
            command_line = _process_command_line(pid).replace("\\", "/").lower()
            if "tools/sx.py" not in command_line:
                print(f"listener teardown: leaving PID {pid} ({name}) on ports "
                      f"{sorted(ports)}: not a tools/sx.py listener")
                continue
        elif name not in ALLOWED_LISTENERS:
            print(f"listener teardown: leaving PID {pid} ({name or 'unknown'}) on ports "
                  f"{sorted(ports)}: not a known listener")
            continue
        port_text = ",".join(str(port) for port in sorted(ports))
        if dry_run:
            print(f"dry-run: would stop listener PID {pid} ({name or image}) on port {port_text}")
            continue
        result = _command_output(["taskkill", "/PID", str(pid), "/T", "/F"])
        if result is not None and result.returncode == 0:
            print(f"stopped host listener PID {pid} ({name or image}) on port {port_text}")
            stopped.append(pid)
        else:
            detail = "" if result is None else " ".join(result.stderr.split())
            print(f"warning: could not stop listener PID {pid} ({name or image}): {detail}",
                  file=sys.stderr)
    return stopped


def build_record(args, stopped):
    payload_hash = args.payload_sha256
    if payload_hash is None:
        for candidate in (ROOT / "out" / "run.exe", ROOT / "run.exe"):
            if candidate.is_file():
                try:
                    payload_hash = sha256_file(candidate)
                except OSError:
                    payload_hash = None
                break
    notes = args.notes
    if stopped:
        notes += "; stopped host listener PID(s) " + ",".join(str(pid) for pid in stopped)
    return {
        "ts": iso_now(),
        "build": args.build,
        "tier": args.tier,
        "route": args.route,
        "attempt_n": args.attempt if args.attempt is not None else next_attempt_number(),
        "outcome": "fail",
        "duration_ms": args.duration_ms,
        "kernel_base": args.kernel_base,
        "payload_sha256": payload_hash,
        "notes": notes,
    }


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dry-run", action="store_true",
                        help="show planned teardown and ledger entry without changing state")
    parser.add_argument("--build", default="unknown", help="console build string")
    parser.add_argument("--tier", type=int, default=1)
    parser.add_argument("--route", choices=["A", "B"])
    parser.add_argument("--attempt", type=int, help="attempt_n override (default: next attempt)")
    parser.add_argument("--duration-ms", type=int)
    parser.add_argument("--kernel-base")
    parser.add_argument("--payload-sha256")
    parser.add_argument("--notes", default="manual cold-cycle recovery")
    args = parser.parse_args(argv)
    if args.tier < 0:
        parser.error("--tier must be non-negative")
    if args.attempt is not None and args.attempt < 1:
        parser.error("--attempt must be at least 1")
    if args.duration_ms is not None and args.duration_ms < 0:
        parser.error("--duration-ms must be non-negative")
    return args


def main(argv=None) -> int:
    args = parse_args(argv)
    stopped = teardown_listeners(dry_run=args.dry_run)
    record = build_record(args, [] if args.dry_run else stopped)
    if args.dry_run:
        print("dry-run: ledger not appended")
        print(json.dumps(record, indent=2))
    else:
        try:
            append_log(record)
        except OSError as exc:
            print(f"recover: could not append {LOG}: {exc}", file=sys.stderr)
            return 1
        print(f"ledger appended: attempt_n={record['attempt_n']} outcome=fail")
    print("1. host listener teardown handled (stop any remaining ncat/sx.py listener)")
    print("2. hold power 10 s, unplug 20 s")
    print("3. boot to dashboard, do not connect to XBL")
    print("4. rerun: python tools/sx.py status")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

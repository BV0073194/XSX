"""Read-only review of a native M28 session and its matching recovery archive."""
import argparse
from datetime import datetime, timezone
import json
import subprocess
import sys
import threading
import zipfile
from pathlib import Path

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from m27.monitor import RIPS, STAGES, run
from m28 import boot_inventory, monitor, platform_report, system_vbi


def check_session(events):
    """Check the current research-only handoff before requesting even a read."""
    rows = iter(events)

    def expect(kind, subject, status, reason=""):
        row = next(rows, None)
        if row is None or (row["kind"], row["subject"], row["status"], row["reason"]) != (
                kind, subject, status, reason):
            raise ValueError(f"Expected {kind} {subject} {status}")
        return row["evidence"]

    for stage in STAGES:
        expect("stage.state", stage, "MediaVerified")
    for stage, rip in zip(STAGES, RIPS, strict=True):
        expect("stage.state", stage, "HandoffAuthorized")
        entry = expect("entry.taken", stage, "EntryTaken")
        vps = entry.get("vps")
        if (entry.get("rip") != hex(rip) or vps != list(range(8))
                or any(type(vp) is not int for vp in vps)):
            raise ValueError(f"Incomplete processor entry for {stage}")
    expect("chain.state", "research", "Committed")
    expect("platform.state", "publisher", "PUBLISHER_UNTRUSTED", "trust_anchor_absent")
    expect("platform.state", "platform", "PLATFORM_UNAVAILABLE", "services_absent")

    names = set()
    for _ in range(46):
        row = next(rows, None)
        if row is None or row["kind"] != "media.integrity" or row["status"] != "MediaVerified" or row["reason"]:
            raise ValueError("Missing verified XVD")
        name, data = row["subject"], row["evidence"]
        digest = data.get("sha256")
        if (name.casefold() in names or not name.casefold().endswith(".xvd") or "/" in name or "\\" in name
                or type(data.get("pages")) is not int or data["pages"] <= 0
                or type(data.get("bytes")) is not int or data["bytes"] < data["pages"] * 4096
                or not isinstance(digest, str) or not monitor.SHA256_HEX.fullmatch(digest)):
            raise ValueError("Invalid or duplicate XVD evidence")
        names.add(name.casefold())
        signature = expect("media.signature", name, "SignatureUnchecked", "no_publisher_key")
        if signature.get("severity") != "warning":
            raise ValueError("Missing signature warning")
        expect("media.cik", name, "CikUnavailable", "no_odk")
    end = expect("session.end", "xbox", "PlatformUnavailable", "services_absent")
    if (not {name.casefold() for name in boot_inventory.PACKAGES} <= names
            or type(end.get("verified")) is not int or end["verified"] != len(names)
            or next(rows, None) is not None):
        raise ValueError("Incomplete boot inventory or unexpected trailing events")


def assess(path, archive, *, provider=None):
    return _assess(path, archive, monitor.read_records(path), provider)


def _assess(path, archive, events, provider):
    check_session(events)
    access = system_vbi.inspect(archive, events, provider=provider)
    # A provider can grant a scoped read only. This tool cannot issue a receipt,
    # transfer control, or turn an offline comparison into a platform decision.
    return {
        "session": str(path),
        "research_stages": list(STAGES),
        "system_read": access,
        "platform_decisions": {row["subject"]: {"status": row["status"], "reason": row["reason"]}
                               for row in events if row["kind"] == "platform.state"},
        "execution_authorized": False,
        "home_started": False,
        "missing": ["Trusted Xbox publisher verification", "SystemOS execution authorization",
                    "Supported SystemOS loader and console platform services"],
    }


def review_live(archive, *, provider=None, stop=None, progress=None, display=None):
    """Keep a fresh signed VM service probe separate from the recovery guest's decisions."""
    stop = stop if stop is not None else threading.Event()
    if stop.is_set():
        raise RuntimeError("Native session cancelled.")
    # This launches a fixed research image. Its result cannot supply Xbox
    # credentials, change the recorded platform state or authorize a handoff.
    try:
        services = monitor.check_vm_services()
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as exc:
        raise RuntimeError(f"Signed WHP service check failed. {exc}") from exc
    if stop.is_set():
        raise RuntimeError("Native session cancelled.")
    if progress is not None:
        progress("vm_services", services)
    native = monitor.ROOT / "out" / "m28" / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S%fZ") / "native"
    native.mkdir(parents=True)
    folder = native.parent
    observed = []

    class Capture(platform_report.FrameCapture):
        def put(self, item):
            super().put(item)
            if display is not None:
                display(*item)

    def accept(event):
        observed.append(event)
        if progress is not None and event["kind"] in ("entry.taken", "media.integrity"):
            progress(event["kind"], event["subject"])

    frames = Capture()
    rc = run(native, accept, frames, stop, True)
    if rc or stop.is_set():
        raise RuntimeError("Native session cancelled." if stop.is_set() else "Native WHP session did not complete.")

    # Keep partial sessions out of the monitor's latest-session lookup. The
    # provider only receives the identity from the validated in-memory snapshot.
    source = native / "events.jsonl"
    pending = folder / "events.tmp"
    journal = source.read_bytes()
    pending.write_bytes(journal)
    events = monitor.read_records(pending)
    if json.dumps(events, sort_keys=True) != json.dumps(observed, sort_keys=True):
        raise ValueError("Native journal differs from the observed session.")
    report = frames.save(folder, events)
    image = platform_report.read_frame(pending)
    if image is None:
        raise ValueError("No matching WHP display for this session.")
    if progress is not None:
        progress("archive", report["display"]["frames"])
    if stop.is_set():
        raise RuntimeError("Native session cancelled.")
    before = archive.stat()
    result = _assess(folder / "events.jsonl", archive, events, provider)
    after = archive.stat()
    if (before.st_ino, before.st_size, before.st_mtime_ns) != (after.st_ino, after.st_size, after.st_mtime_ns):
        raise ValueError("Recovery archive changed during inspection.")
    if (pending.read_bytes() != journal or source.read_bytes() != journal
            or platform_report.read_frame(pending) != image):
        raise ValueError("WHP evidence changed during inspection.")
    if stop.is_set():
        raise RuntimeError("Native session cancelled.")
    pending.replace(folder / "events.jsonl")
    result["display"] = report["display"]
    result["research_vm_services"] = services
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events", nargs="?", type=Path, help="Native events.jsonl (default latest session)")
    parser.add_argument("--live", action="store_true", help="Check signed VM services and a new WHP recovery session")
    parser.add_argument("--archive", type=Path, default=monitor.ROOT / "OSU1_ZipDrop" / "OSU1.zip")
    args = parser.parse_args(argv)
    if args.live and args.events:
        parser.error("--live cannot be combined with a recorded session.")
    try:
        result = (review_live(args.archive) if args.live else
                  assess(args.events or monitor.find_latest_events(), args.archive))
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))
    return 2 if result["system_read"]["status"] in ("ReadFailed", "SourceMismatch") else 10


if __name__ == "__main__":
    raise SystemExit(main())

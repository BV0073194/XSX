"""Read-only review of a native M28 session and its matching recovery archive."""
import argparse
import json
import zipfile
from pathlib import Path

from m27.monitor import RIPS, STAGES
from m28 import boot_inventory, monitor, system_vbi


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
    events = monitor.read_records(path)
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


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events", nargs="?", type=Path, help="Native events.jsonl (default latest session)")
    parser.add_argument("--archive", type=Path, default=monitor.ROOT / "OSU1_ZipDrop" / "OSU1.zip")
    args = parser.parse_args(argv)
    try:
        result = assess(args.events or monitor.find_latest_events(), args.archive)
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))
    return 10  # The recorded Xbox handoff is blocked.


if __name__ == "__main__":
    raise SystemExit(main())

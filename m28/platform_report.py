"""Research guest display capture and observed native session evidence."""
import hashlib
import json
from pathlib import Path


_PPM = b"P6\n1280 720\n255\n"
_RGB_BYTES = 1280 * 720 * 3
_STAGES = ("stage1", "stage2", "stage3")


def describe_services(output):
    """Validate the final line from a fresh signed guest, separate from the recorded session."""
    lines = output.splitlines()
    report = json.loads(lines[-1]) if lines else None
    if (not isinstance(report, dict) or set(report) != {"kind", "vp_ticks", "paused", "resumed"}
            or report["kind"] != "whp.hv1.v1" or not isinstance(report["vp_ticks"], list)
            or len(report["vp_ticks"]) != 8):
        raise ValueError("Incomplete WHP service report. Rebuild the Release executable.")
    ticks = [*report["vp_ticks"], report["paused"], report["resumed"]]
    if (any(type(t) is not int or not 0 < t < 2**64 for t in ticks)
            or any(a >= b for a, b in zip(ticks, ticks[1:]))):
        raise ValueError("Invalid guest clock samples.")
    return ("Live WHP research guest    Processor IDs 0 through 7 verified\n"
            f"Shared clock advanced from {ticks[0]:,} to {ticks[7]:,} ticks (100 ns each). "
            "Pause and resume passed.\nXbox SystemOS was not started.")


def _evidence(events):
    """Summarize observed events, keeping the research chain separate from Xbox."""
    # Hash the decoded records so a CRLF/LF conversion does not change the session.
    records = json.dumps(events, sort_keys=True, separators=(",", ":")).encode()
    latest = {(e["kind"], e["subject"]): e for e in events}

    def state(kind, subject):
        event = latest.get((kind, subject))
        if event is not None:
            status, reason = event["status"], event.get("reason", "")
            if not isinstance(status, str) or not isinstance(reason, str):
                raise ValueError("Invalid native platform state")
            return {"status": status, "reason": reason}

    def count(kind, status):
        return sum(e["status"] == status for (k, _), e in latest.items() if k == kind)

    entered = {stage: set() for stage in _STAGES}
    for e in events:
        stage = e["subject"]
        if e["kind"] == "entry.taken" and e["status"] == "EntryTaken" and stage in entered:
            vps = e.get("evidence", {}).get("vps", [])
            if isinstance(vps, list):
                entered[stage].update(vp for vp in vps if type(vp) is int and 0 <= vp < 8)

    return {
        "version": 1,
        "records_sha256": hashlib.sha256(records).hexdigest(),
        "research": {
            "entered_vps": {stage: len(ids) for stage, ids in entered.items()},
            "committed": latest.get(("chain.state", "research"), {}).get("status") == "Committed",
        },
        "xbox": {
            "publisher": state("platform.state", "publisher"),
            "platform": state("platform.state", "platform"),
            "session": state("session.end", "xbox"),
        },
        "media": {
            "verified": count("media.integrity", "MediaVerified"),
            "signature_unchecked": count("media.signature", "SignatureUnchecked"),
            "cik_unavailable": count("media.cik", "CikUnavailable"),
        },
    }


class FrameCapture:
    """M27 frame sink. Keep one immutable RGB frame and count changes between rounds."""

    def __init__(self):
        self._pixels = None
        self._last_round = None
        self._frames = self._changes = 0

    def full(self):
        return False

    def put(self, item):
        number, pixels = item
        if type(number) is not int or number <= (self._last_round or 0):
            raise ValueError("Research frame rounds must increase")
        if not isinstance(pixels, (bytes, bytearray)) or len(pixels) != _RGB_BYTES:
            raise ValueError("Expected a complete 1280 by 720 RGB frame")
        if self._pixels is not None and pixels != self._pixels:
            self._changes += 1
        self._pixels = bytes(pixels)
        self._last_round = number
        self._frames += 1

    def save(self, folder, events):
        """Write the optional final image and session report before publishing events.jsonl."""
        folder = Path(folder)
        report = _evidence(events)
        checksum = None
        if self._pixels is not None:
            image = _PPM + self._pixels
            checksum = hashlib.sha256(image).hexdigest()
            (folder / "research.ppm").write_bytes(image)
        report["display"] = {
            "frames": self._frames,
            "last_round": self._last_round,
            "changes": self._changes,
            "sha256": checksum,
        }
        (folder / "platform.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        return report


def _read(events_path):
    """Rebuild session facts from JSONL. Only a matching report may supply a frame."""
    path = Path(events_path)
    try:
        with path.open(encoding="utf-8-sig") as stream:
            events = [json.loads(line) for line in stream if line.strip()]
        if not events:
            return None, None, None
        evidence = _evidence(events)
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return None, None, None

    try:
        report = json.loads(path.with_name("platform.json").read_text(encoding="utf-8"))
        display = report.pop("display")
        frames, last, changes = display["frames"], display["last_round"], display["changes"]
        if (report != evidence or any(type(n) is not int for n in (frames, last, changes))
                or not 0 <= changes < frames <= last):
            return evidence, None, None
        size = len(_PPM) + _RGB_BYTES
        with path.with_name("research.ppm").open("rb") as stream:
            image = stream.read(size + 1)
        if (len(image) == size and image.startswith(_PPM)
                and hashlib.sha256(image).hexdigest() == display["sha256"]):
            return evidence, display, image
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass  # Legacy sessions have no display files. Keep their actual event counts.
    return evidence, None, None


def read_frame(events_path):
    """Return checked P6 bytes for Tk PhotoImage, or None when the frame is unavailable."""
    return _read(events_path)[2]


def read_view(events_path):
    """Read the displayed summary and its matching image from a single session snapshot."""
    evidence, display, image = _read(events_path)
    if evidence is None:
        return "No readable session evidence.", None
    research, media, xbox = evidence["research"], evidence["media"], evidence["xbox"]
    entries = ", ".join(f"{research['entered_vps'][stage]}/8" for stage in _STAGES)
    handoff = "Research handoff committed" if research["committed"] else "No research commit recorded"
    frame = "No matching research frame."
    if display:
        frame = (f"Research display recorded {display['frames']} frames and {display['changes']} changes. "
                 f"Last round {display['last_round']}.")

    def status(record):
        if record is None:
            return "unreported"
        name = {"PLATFORM_UNAVAILABLE": "unavailable", "PUBLISHER_UNTRUSTED": "untrusted"}.get(record["status"])
        if name is None:
            return "unknown"
        reason = record["reason"]
        return name + (f" ({reason.replace('_', ' ')})" if reason else "")

    summary = "\n".join([
        f"{handoff}. VP entries by stage {entries}.",
        frame,
        f"Xbox platform {status(xbox['platform'])}. Publisher {status(xbox['publisher'])}.",
        f"Native inventory recorded {media['verified']} verified XVDs, "
        f"{media['signature_unchecked']} unchecked signatures and {media['cik_unavailable']} unavailable CIKs.",
    ])
    return summary, image


def read_summary(events_path):
    return read_view(events_path)[0]

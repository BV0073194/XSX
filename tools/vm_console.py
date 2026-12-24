"""Windows end of the fixed research guest's display and power controls."""
import json
from pathlib import Path
import queue
import subprocess
import sys
import threading
import zlib

from PIL import Image

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    __package__ = "tools"

from .vm_library import PROFILE


ROOT = Path(__file__).resolve().parents[1]
KEYS = {"Up": "up", "Down": "down", "Left": "left", "Right": "right", "Return": "ret",
        "Escape": "esc", "space": "spc", "Tab": "tab"}
DESKTOP_KEYS = {k: v for k, v in KEYS.items() if k != "Tab"}
DESKTOP_KEYS.update(BackSpace="back", b="back", B="back")
DESKTOP_COMMANDS = {"pause": b"P", "resume": b"R", "stop": b"X", "key esc": b"X",
                    "key left": b"\x25", "key up": b"\x26", "key right": b"\x27", "key down": b"\x28",
                    "key ret": b"\r", "key back": b"\x08", "key spc": b" "}
COMMANDS = {"pause", "resume", "stop", *("key " + key for key in KEYS.values())}
MAX_FRAME = 4096 * 4096 * 3 + 64


def read_message(pipe):
    line = pipe.readline(65537)
    if not line:
        return None
    if len(line) > 65536 or not line.endswith(b"\n"):
        raise ValueError("Incomplete console message")
    message = json.loads(line)
    if not isinstance(message, dict):
        raise ValueError("Expected console event")
    kind = message.get("kind")
    if kind != "frame":
        value = message.get("value")
        if kind not in ("log", "state", "verified", "error") or not isinstance(value, str):
            raise ValueError("Unknown console message")
        if kind == "state" and value not in ("running", "paused", "stopped"):
            raise ValueError("Unknown power state")
        return kind, value
    size = message.get("size")
    if type(size) is not int or not 0 < size <= MAX_FRAME + 65536:
        raise ValueError("Invalid console frame size")
    packed = pipe.read(size)
    decoder = zlib.decompressobj()
    raw = decoder.decompress(packed, MAX_FRAME + 1)
    if len(packed) != size or not decoder.eof or decoder.unused_data or len(raw) > MAX_FRAME:
        raise ValueError("Incomplete or oversized console frame")
    fmt, dimensions, depth, pixels = raw.split(b"\n", 3)
    width, height = map(int, dimensions.split())
    if (fmt != b"P6" or depth != b"255" or not 1 <= width <= 4096 or not 1 <= height <= 4096
            or len(pixels) != width * height * 3):
        raise ValueError("Invalid guest display")
    return "frame", Image.frombytes("RGB", (width, height), pixels)


def dashboard_events(pipe):
    """Only the native dashboard child writes this 640×360 RGBA stream."""
    last = None
    while tag := pipe.read(1):
        if tag in (b"P", b"R"):
            yield "state", "paused" if tag == b"P" else "running"
            continue
        if tag != b"F":
            raise ValueError("Unknown dashboard message")
        frame = pipe.read(640 * 360 * 4)
        if len(frame) != 640 * 360 * 4:
            raise ValueError("Incomplete dashboard frame")
        if last is None:
            yield "state", "running"
        if frame != last:
            yield "frame", Image.frombytes("RGB", (640, 360), frame, "raw", "RGBX")
            last = frame


class Session:
    def __init__(self, profile):
        self.custom = bool(PROFILE.fullmatch(profile))
        if not self.custom and profile not in ("m11", "m12", "ssd", "dashboard", "windows", "ubuntu"):
            raise ValueError("Unknown research guest")
        self.dashboard = profile == "dashboard"
        self.desktop = self.custom or profile in ("windows", "ubuntu")
        self.events = queue.Queue(maxsize=48)
        if self.dashboard:
            args = [str(ROOT / "build/Release/xsx.exe"), "dashboard-console"]
        elif self.desktop:
            args = [sys.executable, "-B", "-m", "tools.desktop_guest", profile]
        else:
            args = ["wsl.exe", "-d", "Ubuntu", "--", "python3", "-B", "tools/vm_guest.py", profile]
        self.process = subprocess.Popen(args, cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        self.logger = threading.Thread(target=self.read_log, daemon=True)
        self.logger.start()
        threading.Thread(target=self.receive, daemon=True).start()

    def read_log(self):
        with self.process.stderr as stream:
            for line in stream:
                self.events.put(("log", line.decode("utf-8", "replace").replace("\0", "")))

    def receive(self):
        proc = self.process
        try:
            with proc.stdout:
                if self.dashboard:
                    for event in dashboard_events(proc.stdout):
                        self.events.put(event)
                else:
                    while (event := read_message(proc.stdout)) is not None:
                        self.events.put(event)
        except (ValueError, OSError, zlib.error) as exc:
            self.events.put(("error", f"Cannot read guest display. {exc}"))
        finally:
            try:
                proc.stdin.close()  # EOF asks the backend to release its child.
            except OSError:
                pass
            try:
                proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
            self.logger.join()
            self.events.put(("exit", proc.returncode))

    def send(self, command):
        if self.desktop:
            from .desktop_guest import is_desktop_input
            if (command not in ("pause", "resume", "stop") and not (self.custom and command == "shutdown")
                    and not is_desktop_input(command)):
                raise ValueError("Unknown desktop control")
        elif command not in (DESKTOP_COMMANDS if self.dashboard else COMMANDS):
            raise ValueError("Unknown VM control")
        try:
            self.process.stdin.write(DESKTOP_COMMANDS[command] if self.dashboard else (command + "\n").encode("ascii"))
            self.process.stdin.flush()
        except (OSError, ValueError):
            return False  # The reader reports process exit and any diagnostic.
        return True

"""Windows end of the fixed research guest's display and power controls."""
import json
from pathlib import Path
import queue
import subprocess
import tempfile
import threading
import zlib

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
KEYS = {"Up": "up", "Down": "down", "Left": "left", "Right": "right", "Return": "ret",
        "Escape": "esc", "space": "spc", "Tab": "tab"}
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


class Session:
    def __init__(self, profile):
        if profile not in ("m11", "m12"):
            raise ValueError("Unknown research guest")
        self.events = queue.SimpleQueue()
        self.errors = tempfile.TemporaryFile()
        try:
            self.process = subprocess.Popen(
                ["wsl.exe", "-d", "Ubuntu", "--", "python3", "-B", "tools/vm_guest.py", profile],
                cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.errors,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        except OSError:
            self.errors.close()
            raise
        threading.Thread(target=self.receive, daemon=True).start()

    def receive(self):
        proc = self.process
        try:
            with proc.stdout:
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
            with self.errors:
                if proc.returncode:
                    self.errors.seek(0)
                    detail = self.errors.read(2048).decode("utf-8", "replace").replace("\0", "").strip()
                    if detail:
                        self.events.put(("log", detail))
            self.events.put(("exit", proc.returncode))

    def send(self, command):
        if command not in COMMANDS:
            raise ValueError("Unknown VM control")
        try:
            self.process.stdin.write((command + "\n").encode("ascii"))
            self.process.stdin.flush()
        except (OSError, ValueError):
            return False  # The reader reports process exit and any diagnostic.
        return True

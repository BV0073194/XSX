"""Check live QEMU scanout against the signed research kernel's boot screens."""
from pathlib import Path
import os
import shutil
import tempfile
import time


# Five columns, least significant bit at the top. Keep a reference independent
# of the kernel image so broken rendering cannot redefine the expected result.
FONT = {
    " ": (0, 0, 0, 0, 0),
    "0": (62, 65, 65, 65, 62), "1": (0, 66, 127, 64, 0),
    "2": (98, 81, 73, 73, 70), "3": (34, 65, 73, 73, 54),
    "4": (24, 20, 18, 127, 16), "5": (39, 69, 69, 69, 57),
    "6": (62, 73, 73, 73, 48), "7": (1, 113, 9, 5, 3),
    "A": (126, 9, 9, 9, 126), "B": (127, 73, 73, 73, 54),
    "C": (62, 65, 65, 65, 34), "D": (127, 65, 65, 34, 28),
    "E": (127, 73, 73, 73, 65), "F": (127, 9, 9, 9, 1),
    "G": (62, 65, 73, 73, 122), "H": (127, 8, 8, 8, 127),
    "I": (0, 65, 127, 65, 0), "J": (32, 64, 64, 63, 0),
    "K": (127, 8, 20, 34, 65), "L": (127, 64, 64, 64, 64),
    "M": (127, 2, 12, 2, 127), "N": (127, 4, 8, 16, 127),
    "O": (62, 65, 65, 65, 62), "P": (127, 9, 9, 9, 6),
    "Q": (62, 65, 81, 33, 94), "R": (127, 9, 25, 41, 70),
    "S": (38, 73, 73, 73, 50), "T": (1, 1, 127, 1, 1),
    "U": (63, 64, 64, 64, 63), "V": (31, 32, 64, 32, 31),
    "W": (127, 32, 24, 32, 127), "X": (99, 20, 8, 20, 99),
}
PANEL = bytes.fromhex("122239")
MINT = bytes.fromhex("72ebc7")
TILE = bytes.fromhex("194549")
CAPTIONS = {
    "M11": (38, 405, "99b5cf", "TEST COMPLETE    CLOSE WINDOW TO EXIT"),
    "M12": (44, 532, "a0bbd7", "DEVELOPMENT KERNEL    NO XBOX CODE EXECUTED"),
    "install": (44, 526, "f2f8ff", "INSTALL COMPLETE    POWERING OFF"),
    "cold": (44, 501, "72ebc7", "COLD BOOT COMPLETE    SIGNED KERNEL ONLINE"),
}


def read_frame(stream):
    """Read QEMU's binary PPM format. EOFError means a capture may still be in progress."""
    magic, dimensions, depth = (stream.readline(32) for _ in range(3))
    if not depth.endswith(b"\n"):
        raise EOFError("Incomplete display header")
    if magic != b"P6\n" or depth != b"255\n":
        raise ValueError("Expected an 8-bit RGB PPM")
    width, height = map(int, dimensions.split())
    if not (800 <= width <= 4096 and 600 <= height <= 4096):
        raise ValueError("Unexpected firmware display dimensions")
    size = width * height * 3
    rgb = stream.read(size + 1)
    if len(rgb) < size:
        raise EOFError("Incomplete display pixels")
    if len(rgb) > size:
        raise ValueError("Trailing display data")
    return width, height, rgb


def verify_frame(phase, width, height, rgb):
    """Match the panel and all pixels of the selected text at any supported resolution."""
    panel_w, panel_h = (720, 460) if phase == "M11" else (740, 580)
    left, top = (width - panel_w) // 2, (height - panel_h) // 2

    def expect(x, y, row, label):
        pos = ((top + y) * width + left + x) * 3
        if rgb[pos:pos + len(row)] != row:
            raise ValueError(f"{phase} display mismatch at row {top + y} in {label!r}")

    def caption(x, y, text, ink, paper=PANEL):
        for bit in range(7):
            row = b"".join((ink if col & (1 << bit) else paper) * 2
                           for char in text for col in (*FONT[char], 0))
            for dy in (0, 1):
                expect(x, y + bit * 2 + dy, row, text)

    accent = bytes.fromhex("62e6bc") if phase == "M11" else MINT
    expect(0, 0, accent * panel_w, "top stripe")
    if phase != "M11":
        for cpu in range(8):
            caption(52 + cpu * 83, 202, f"CPU {cpu}", MINT, TILE)
    x, y, color, text = CAPTIONS[phase]
    caption(x, y, text, bytes.fromhex(color))


def check_display(vm, cwd, phase, screenshot):
    # An old screenshot cannot satisfy this boot. Use a unique path relative
    # to QEMU's working directory and wait for the monitor to finish writing.
    with tempfile.TemporaryDirectory(dir=cwd) as folder:
        path = Path(folder) / "frame.ppm"
        vm.stdin.write(f"screendump {path.parent.name}/frame.ppm\n".encode("ascii"))
        vm.stdin.flush()
        deadline = time.monotonic() + 5
        while True:
            try:
                with path.open("rb") as stream:
                    width, height, rgb = read_frame(stream)
                break
            except (FileNotFoundError, PermissionError, EOFError) as exc:
                if vm.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError(f"{phase} did not produce a complete display") from exc
                time.sleep(0.02)
        verify_frame(phase, width, height, rgb)
        if output := os.environ.get("XSX_TEST_FRAMES"):
            # The WSL tests keep their SSD in a disposable directory. Preserve
            # the checked pixels for negative tests before that directory closes.
            shutil.copyfile(path, Path(output) / f"{phase}.ppm")
            if screenshot.is_file():
                shutil.copyfile(screenshot, Path(output) / f"{phase}.png")
        print(f"PASS display {phase} {width}x{height}  {CAPTIONS[phase][3]}", flush=True)

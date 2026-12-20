"""Run the existing signed kernel boot tests with the lab's WSL QEMU tools."""
import argparse
import io
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
QEMU = BUILD / "m22/q/usr"
OVMF = BUILD / "m22/edk/usr/share/OVMF/OVMF.fd"


def check_display_failures(frames):
    """Use a real cold boot as the baseline so each change breaks one check."""
    sys.path.insert(0, str(ROOT / "firmware/signed"))
    from boot_display import read_frame, verify_frame

    cold = (frames / "cold.ppm").read_bytes()
    width, height, rgb = read_frame(io.BytesIO(cold))
    verify_frame("cold", width, height, rgb)
    # Fill the CPU 7 label with its tile color, leaving the other seven intact.
    altered = bytearray(rgb)
    x = (width - 740) // 2 + 52 + 7 * 83
    y = (height - 580) // 2 + 202
    for row in range(y, y + 14):
        pos = (row * width + x) * 3
        altered[pos:pos + 60 * 3] = bytes.fromhex("194549") * 60
    for case, check in (
        ("blank frame", lambda: verify_frame("cold", width, height, bytes(len(rgb)))),
        ("missing CPU", lambda: verify_frame("cold", width, height, altered)),
        ("wrong stage", lambda: verify_frame("install", width, height, rgb)),
        ("truncated frame", lambda: read_frame(io.BytesIO(cold[:-1]))),
        ("extra data", lambda: read_frame(io.BytesIO(cold + b"x"))),
    ):
        try:
            check()
        except (ValueError, EOFError):
            print(f"PASS display rejected {case}", flush=True)
        else:
            raise RuntimeError(f"Accepted {case}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--save-frames", type=Path, metavar="DIR",
                        help="Copy the checked research screens to a new directory after all tests pass")
    args = parser.parse_args()
    if args.save_frames and args.save_frames.exists():
        parser.error("Choose a new directory for the captured frames.")
    image_tool = shutil.which("qemu-img")
    if sys.platform != "linux" or not image_tool:
        raise SystemExit("Run under WSL with qemu-img available.")
    for path in (QEMU / "bin/qemu-system-x86_64", OVMF):
        if not path.is_file():
            raise SystemExit(f"Missing prepared lab dependency {path}")

    # Both scripts resolve their build tree from __file__. Keep all their
    # writable outputs, including the fresh installer SSD, in a private tree.
    with tempfile.TemporaryDirectory(prefix="xsx-uefi-") as temp:
        work = Path(temp)
        scripts = work / "firmware/signed"
        scripts.mkdir(parents=True)
        for name in ("boot.py", "ssd.py", "boot_display.py"):
            shutil.copyfile(ROOT / "firmware/signed" / name, scripts / name)

        lab = work / "build"
        for name in ("lab-kernel.efi", "signed-esp.img", "rejected-esp.img",
                     "m12/lab-kernel.efi", "m12/signed-esp.img", "m12/rejected-esp.img",
                     "m15/installer/esp.img", "m15/installer/lab-kernel.efi",
                     "m15/system/esp.img", "m15/system/lab-kernel.efi", "recovery.ntfs"):
            target = lab / name
            target.parent.mkdir(exist_ok=True, parents=True)
            target.symlink_to((BUILD / name).resolve(strict=True))

        # Adapt the Windows distribution layout without changing test arguments,
        # signature assertions, pass markers or the installed QEMU environment.
        tools = lab / "qemu"
        (tools / "share").mkdir(parents=True)
        (tools / "share/edk2-x86_64-code.fd").symlink_to(OVMF)
        (tools / "qemu-img.exe").symlink_to(image_tool)
        launcher = tools / "qemu-system-x86_64.exe"
        launcher.write_text(
            '#!/bin/sh\n'
            'export LD_LIBRARY_PATH="$XSX_QEMU_USR/lib/x86_64-linux-gnu"\n'
            'exec "$XSX_QEMU_USR/bin/qemu-system-x86_64" -L "$XSX_QEMU_USR/share/qemu" '
            '-L "$XSX_QEMU_USR/share/seabios" "$@"\n', encoding="utf-8")
        launcher.chmod(0o700)
        frames = work / "frames"
        frames.mkdir()
        env = dict(os.environ, XSX_QEMU_USR=str(QEMU), XSX_TEST_FRAMES=str(frames))
        for test in (("boot.py", "--test"), ("boot.py", "--platform", "--test"),
                     ("ssd.py", "--test")):
            subprocess.run([sys.executable, "-B", scripts / test[0], *test[1:]],
                           cwd=work, env=env, check=True)
            print("PASS", *test, flush=True)
        check_display_failures(frames)
        if args.save_frames:
            shutil.copytree(frames, args.save_frames)
            print(f"Saved research frames to {args.save_frames}")


if __name__ == "__main__":
    main()

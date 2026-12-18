"""Prepare a standalone Windows evaluation SSD without touching host disks."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

build = Path(__file__).resolve().parents[2] / "build"
folder = build / "m16"
folder.mkdir(exist_ok=True)
tool = build / "qemu/qemu-img.exe"
source = folder / "eval.vhdx"
disk = folder / "windows.qcow2"
url = "https://aka.ms/WinServ2025vhd-enus"


def metadata(path):
    return json.loads(subprocess.check_output([tool, "info", "--output=json", path]))


def prepare():
    if disk.exists():
        sys.exit("The persistent SSD already exists. Launch windows-boot.cmd.")
    if not source.exists():
        tmp = folder / "server-download.partial"
        subprocess.run(["curl.exe", "-fLsS", "--retry", "3", "-C", "-", url, "-o", tmp], check=True)
        tmp.rename(source)
    info = metadata(source)
    if info["format"] != "vhdx" or info.get("backing-filename"):
        sys.exit("Expected a standalone Microsoft VHDX")
    with source.open("rb") as f:
        fingerprint = hashlib.file_digest(f, "sha256").hexdigest()
    print(f"Source SHA-256 {fingerprint}", flush=True)
    tmp = folder / "converting.qcow2"
    if tmp.exists():
        sys.exit("An unfinished conversion exists. Inspect converting.qcow2 before retrying.")
    subprocess.run([tool, "convert", "-f", "vhdx", "-O", "qcow2", source, tmp], check=True)
    subprocess.run([tool, "check", tmp], check=True)
    converted = metadata(tmp)
    if converted.get("backing-filename") or converted["virtual-size"] != info["virtual-size"]:
        raise ValueError("Unexpected converted SSD layout")
    subprocess.run([tool, "compare", "-f", "vhdx", "-F", "qcow2", source, tmp], check=True)
    tmp.rename(disk)
    (folder / "source.json").write_text(json.dumps(dict(url=url, sha256=fingerprint,
        bytes=source.stat().st_size, capacity=info["virtual-size"]), indent=2))


if __name__ == "__main__":
    prepare()

"""Wrap the unmodified NTFS volume in a single MBR partition for Windows."""
from pathlib import Path
import shutil
import struct

build = Path(__file__).resolve().parents[1] / "build"
src = build / "recovery.ntfs"
dest = build / "m13/recovery.img"
if src.stat().st_size != 8 << 30:
    raise ValueError("Expected 8 GiB recovery volume")
mbr = bytearray(512)
struct.pack_into("<I", mbr, 440, 0x58535813)
struct.pack_into("<B3sB3sII", mbr, 446, 0, b"\x20\x21\0", 7, b"\xfe\xff\xff", 2048, 16777216)
mbr[510:] = b"\x55\xaa"
tmp = dest.with_suffix(".partial")
with src.open("rb") as volume, tmp.open("wb") as out:
    out.write(mbr)
    out.seek(1048576)
    shutil.copyfileobj(volume, out, 8 << 20)
tmp.replace(dest)

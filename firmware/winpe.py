"""Build a 512 MiB FAT16 partition for the isolated WinPE guest."""
from pathlib import Path
import os, struct, sys

root = Path(__file__).resolve().parents[1] / "build"
boot = Path(os.environ["SystemRoot"]) / "Boot"
pe = root / "pe"
pe.mkdir(parents=True, exist_ok=True)
tree = {
    "EFI": {"BOOT": {"BOOTX64.EFI": boot / "EFI/bootmgfw.efi"},
            "MICROSOFT": {"BOOT": {"BCD": boot / "DVD/EFI/BCD"}}},
    "BOOT": {"BOOT.SDI": boot / "DVD/EFI/boot.sdi"},
    "SOURCES": {"BOOT.WIM": pe / "winpe.wim"},
}
image = pe / "sata.img"
if "--menu" in sys.argv:
    lab = root / "m13"
    if "--inspect" in sys.argv:
        lab = root / "m14"
    lab.mkdir(parents=True, exist_ok=True)
    image = lab / "boot-menu.img"
    tree["EFI"]["BOOT"] = {"BOOTX64.EFI": lab / "menu.efi",
                           "LAB.EFI": root / "m12/loader.efi",
                           "CHECK.EFI": root / "recovery.efi"}
    tree["EFI"]["MICROSOFT"]["BOOT"]["BOOTMGFW.EFI"] = boot / "EFI/bootmgfw.efi"
    tree["SOURCES"]["BOOT.WIM"] = lab / "boot.wim"
# FAT long name for Microsoft with the conventional MICROS~1 short alias.
cluster = 16384
fat = bytearray(65536)
struct.pack_into("<HH", fat, 0, 0xfff8, 0xffff)
next_free = 2
offset = 2048 * 512
data_start = offset + (1 + 256 + 32) * 512

def entry(name, isdir, first, size=0):
    base, _, ext = name.partition(".")
    assert len(base)<=8 and len(ext)<=3
    return struct.pack("<11sB14xHI", f"{base:8}{ext:3}".encode(), 16 if isdir else 32, first, size)

def directory(items, first=0, parent=0):
    global next_free
    buf = bytearray()
    if first:
        buf += entry(".", True, first) + entry("..", True, parent)
        buf[:2], buf[32:34] = b". ", b".."
    for name, value in items.items():
        folder = isinstance(value, dict)
        size = 0 if folder else value.stat().st_size
        n = max(1, (size + cluster - 1)//cluster)
        start = next_free
        next_free += n
        assert data_start + (next_free-2)*cluster <= offset + (512<<20)
        for i in range(start,next_free):
            struct.pack_into("<H",fat,2*i,i+1 if i+1<next_free else 65535)
        if name == "MICROSOFT":
            name = "MICROS~1"
            checksum = 0
            for c in b"MICROS~1   ":
                checksum = (((checksum>>1) | (checksum<<7)) + c) & 255
            s = "Microsoft\0\uffff\uffff\uffff".encode("utf-16le")
            buf += struct.pack("<B10sBBB12sH4s",65,s[:10],15,0,checksum,s[10:22],0,s[22:])
        buf += entry(name,folder,start,size)
        out.seek(data_start + (start-2)*cluster)
        if folder:
            directory(value,start,first)
        else:
            import shutil
            with value.open("rb") as f:
                shutil.copyfileobj(f,out)
    out.seek(data_start + (first-2)*cluster if first else data_start-16384)
    out.write(buf)

with image.open("wb") as out:
    out.truncate(offset + (512<<20))
    out.seek(440)
    out.write(struct.pack("<IH",0x58535839,0))
    out.write(struct.pack("<B3sB3sII",128,b"\x20\x21\x00",0x0e,b"\xfe\xff\xff",2048,1048576))
    out.seek(510)
    out.write(b"\x55\xaa")
    out.seek(offset)
    out.write(struct.pack("<3s8sHBHBHHBHHHII3BI11s8s",b"\xeb\x3c\x90",b"XSX-VM  ",512,32,1,2,512,0,248,128,63,255,2048,1048576,128,0,41,9,b"XSX WINPE  ",b"FAT16   "))
    out.seek(offset+510)
    out.write(b"\x55\xaa")
    directory(tree)
    out.seek(offset+512)
    out.write(fat*2)

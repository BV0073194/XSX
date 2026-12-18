"""Build the signed installer's GPT and EFI payload. No disk access by the host."""
from pathlib import Path
from struct import pack_into
from uuid import UUID, uuid4
from zlib import crc32

sectors = 10**12 // 512
first = 2048
esp = bytearray(Path("../system/esp.img").read_bytes())
assert len(esp) == 16 << 20 and esp[510:512] == b"\x55\xaa"
pack_into("<I", esp, 28, first)
mbr = bytearray(512)
pack_into("<B3sB3sII", mbr, 446, 0, b"\0\2\0", 0xee, b"\xff"*3, 1, sectors-1)
mbr[510:] = b"\x55\xaa"
entries = bytearray(128 * 128)
disk = uuid4().bytes_le
pack_into("<16s16sQQQ72s", entries, 0, UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le,
          uuid4().bytes_le, first, first+len(esp)//512-1, 0, "XSX development".encode("utf-16le"))


def header(at, other, table):
    h = bytearray(512)
    pack_into("<8sIIIIQQQQ16sQIII", h, 0, b"EFI PART", 0x10000, 92, 0, 0,
              at, other, 34, sectors-34, disk, table, 128, 128, crc32(entries))
    pack_into("<I", h, 16, crc32(h[:92]))
    return h


# The target must be freshly created. Skip the unused FAT data region.
used = (len(esp.rstrip(b"\0")) + 4095) // 4096 * 4096
parts = [("backup", sectors-33, entries + header(sectors-1, 1, sectors-33)),
         ("system", first, esp[:used]),
         ("primary", 0, mbr + header(1, sectors-1, 2) + entries)]
with Path("payload.inc").open("w") as out:
    for name, lba, data in parts:
        out.write(f"constexpr u64 {name}Lba={lba};\nstatic const u8 {name}Bytes[]={{\n")
        for i in range(0, len(data), 64):
            out.write(",".join(map(str,data[i:i+64]))+",\n")
        out.write("};\n")

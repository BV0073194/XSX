"""Create only a new, sparse 8 GiB FAT32 disk. Never reformat existing media."""
from pathlib import Path
import struct, ctypes, msvcrt, sys
path = Path(__file__).resolve().parents[1] / "build/m23/internal.img"
if "--smoke" in sys.argv:
    path = path.with_name("test-ssd.img")
path.parent.mkdir(exist_ok=True, parents=True)
sectors = 1 << 24
if path.exists():
    if path.stat().st_size != sectors*512:
        raise ValueError("Unexpected existing SSD size")
else:
    with path.open("xb") as f:
        n = ctypes.c_ulong()
        if not ctypes.windll.kernel32.DeviceIoControl(ctypes.c_void_p(msvcrt.get_osfhandle(f.fileno())),0x900c4,None,0,None,0,ctypes.byref(n),None):
            raise ctypes.WinError()
        f.seek(sectors*512-1)
        f.write(bytes(1))
        def write(lba,data):
            f.seek(lba*512)
            f.write(data)
        f.seek(440)
        f.write(b'XS23')
        f.seek(446)
        f.write(struct.pack('<B3sB3sII',0,b'\x20\x21\0',12,b'\xfe\xff\xff',2048,sectors-2048))
        f.seek(510)
        f.write(b'\x55\xaa')
        boot=bytearray(512)
        boot[:11]=b'\xeb\x58\x90MSWIN4.1'
        struct.pack_into('<HBHBHHBHHHIIIHHIHH',boot,11,512,8,32,2,0,0,248,0,63,255,2048,sectors-2048,16384,0,0,2,1,6)
        boot[64:90]=b'\x80\0\x29XS23XSXSSD     FAT32   '
        boot[510:]=b'\x55\xaa'
        for base in (2048,2054):
            write(base,boot)
            write(base+1,b'RRaA'+bytes(480)+b'rrAa'+b'\xff'*8+bytes(14)+b'\x55\xaa')
        for fat in (2080,2080+16384):
            write(fat,struct.pack('<III',0xffffff8,0xfffffff,0xfffffff))
        write(2080+32768,b'XSXSSD     \x08')

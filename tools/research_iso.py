"""Package and test only the signed M11 research guest as an x86-64 UEFI CD."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from tools.vm_guest import BUILD, EMULATOR, OVMF, QEMU, qmp, qmp_reply, verify


NAME = "XSX-Research-M11"
BLOCK, ROOT_LBA, CATALOG, ESP_LBA = 2048, 21, 22, 24
ESP_SIZE = 16 << 20
DATE = bytes((126, 1, 1, 0, 0, 0, 0))  # Reproducible ISO metadata.


def both(value, size):
    return value.to_bytes(size, "little") + value.to_bytes(size, "big")


def record(identifier, sector, size, directory=False):
    # ECMA-119 requires each directory record to end on a two-byte boundary.
    length = (33 + len(identifier) + 1) & ~1
    data = (bytes((length, 0)) + both(sector, 4) + both(size, 4) + DATE
            + bytes((2 if directory else 0, 0, 0)) + both(1, 2)
            + bytes((len(identifier),)) + identifier)
    return data.ljust(length, b"\0")


def iso_image(esp):
    """Wrap the original FAT volume without changing any of its bytes."""
    if len(esp) != ESP_SIZE or esp[510:512] != b"\x55\xaa":
        raise ValueError("Expected the 16 MiB FAT boot image from signed_boot.")
    blocks = ESP_LBA + len(esp) // BLOCK
    data = bytearray(blocks * BLOCK)

    def sector(lba):
        return memoryview(data)[lba * BLOCK:(lba + 1) * BLOCK]

    # Primary volume descriptor, boot record and terminator.
    pvd = sector(16)
    pvd[:7] = b"\x01CD001\x01"
    pvd[8:40] = b"XSX WORKSTATION".ljust(32)
    pvd[40:72] = b"XSX_RESEARCH_M11".ljust(32)
    pvd[80:88] = both(blocks, 4)
    pvd[120:140] = both(1, 2) * 2 + both(BLOCK, 2) + both(10, 4)
    struct.pack_into("<I", pvd, 140, 19)
    struct.pack_into(">I", pvd, 148, 20)
    pvd[156:190] = record(b"\0", ROOT_LBA, BLOCK, True)
    pvd[190:813] = b" " * 623
    pvd[813:881] = b"2026010100000000\0" * 2 + b"0000000000000000\0" * 2
    pvd[881] = 1
    boot = sector(17)
    boot[:7] = b"\x00CD001\x01"
    boot[7:39] = b"EL TORITO SPECIFICATION".ljust(32, b"\0")
    struct.pack_into("<I", boot, 71, CATALOG)
    sector(18)[:7] = b"\xffCD001\x01"

    for lba, order in ((19, "<"), (20, ">")):
        struct.pack_into(order + "BBIHBB", sector(lba), 0, 1, 0, ROOT_LBA, 1, 0, 0)
    entries = (record(b"\0", ROOT_LBA, BLOCK, True) + record(b"\1", ROOT_LBA, BLOCK, True)
               + record(b"BOOT.CAT;1", CATALOG, BLOCK) + record(b"EFI.IMG;1", ESP_LBA, len(esp)))
    sector(ROOT_LBA)[:len(entries)] = entries

    # El Torito validation entry, EFI platform, no emulation. The length counts
    # 512-byte sectors, whereas the address counts 2048-byte ISO blocks.
    cat = sector(CATALOG)
    cat[:2] = b"\x01\xef"
    cat[30:32] = b"\x55\xaa"
    struct.pack_into("<H", cat, 28, -sum(struct.unpack_from("<16H", cat)) & 0xffff)
    struct.pack_into("<BBHHHI", cat, 32, 0x88, 0, 0, 0, len(esp) // 512, ESP_LBA)
    data[ESP_LBA * BLOCK:] = esp
    return data


def compile_uefi(check_only):
    # Use the very same local clang and lld-link as the existing signed_boot
    # target. Windows interop needs a Windows-backed working directory in WSL.
    lines = (BUILD / "CMakeCache.txt").read_text().splitlines()

    def tool(key, name):
        path = next(s.split("=", 1)[1] for s in lines if s.startswith(key + ":FILEPATH="))
        local = Path(subprocess.check_output(["wslpath", "-u", path], text=True).strip())
        if not local.is_file() or local.name.lower() != name:
            raise ValueError(f"Missing {name} from the current CMake configuration.")
        return local

    compiler = tool("assembler", "clang.exe")
    linker = tool("efi_linker", "lld-link.exe")
    flags = [compiler, "--target=x86_64-pc-windows-msvc", "-std=c++23", "-O2", "-ffreestanding",
             "-fno-stack-protector", "-fno-exceptions", "-fno-rtti", "-mno-red-zone"]
    if check_only:
        subprocess.run([*flags, "-fsyntax-only", "../tools/research_uefi.cpp"], cwd=BUILD, check=True)
        return None
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="m11-uefi-") as tmp:
        subprocess.run([*flags, "-c", "../../tools/research_uefi.cpp", "-o", "report.obj"], cwd=tmp, check=True)
        subprocess.run([linker, "/subsystem:efi_application", "/entry:efi_main", "/nodefaultlib", "/machine:x64",
                        "/opt:ref", "/timestamp:0", "/out:report.efi", "report.obj"], cwd=tmp, check=True)
        return (Path(tmp) / "report.efi").read_bytes()


def with_report(esp, report):
    """Add one EFI program to an in-memory copy of firmware/fat.rs's fixed FAT16 layout."""
    directory = 163 * 512 + 64
    size = struct.unpack_from("<I", esp, directory + 28)[0]
    first = 4 + (size + 1023) // 1024
    count = (len(report) + 1023) // 1024
    offset = 161 * 512 + (first - 2) * 1024
    if (not report.startswith(b"MZ") or offset + count * 1024 > len(esp)
            or any(esp[directory + 32:directory + 64])
            or esp[512:65 * 512] != esp[65 * 512:129 * 512]):
        raise ValueError("Unexpected M11 FAT layout or diagnostic size.")
    disk = bytearray(esp)
    for fat in (512, 65 * 512):
        for cluster in range(first, first + count):
            pos = fat + cluster * 2
            if disk[pos:pos + 2] != b"\0\0":
                raise ValueError("Expected a free FAT cluster for the UEFI report.")
            successor = cluster + 1 if cluster + 1 < first + count else 0xffff
            struct.pack_into("<H", disk, pos, successor)
    # The original M11 loader stays byte-for-byte at its original offset.
    disk[directory:directory + 11] = b"M11     EFI"
    struct.pack_into("<11sB14xHI", disk, directory + 32, b"BOOTX64 EFI", 32, first, len(report))
    disk[offset:offset + len(report)] = report
    return disk


def check_report(log, cpus, memory_mb):
    """Reject missing, duplicate, out-of-order and implausible firmware data."""
    section, marker, _ = log.partition("Modified kernel rejected")
    if not marker or "UEFI hardware report" not in section:
        raise ValueError("Missing pre-handoff UEFI hardware report.")

    def read(label):
        lines = [s.strip()[len(label):].strip() for s in section.splitlines() if s.strip().startswith(label)]
        if len(lines) != 1 or not lines[0].isascii() or not lines[0].isdecimal():
            raise ValueError(f"Missing or malformed firmware metric {label}")
        return int(lines[0])

    total, enabled = read("Logical processors"), read("Enabled processors")
    free, regions = read("Free RAM (MiB)"), read("Memory regions")
    width, height = read("Display width (px)"), read("Display height (px)")
    nvme = read("NVMe interfaces")
    if (nvme != 0 or total != cpus or enabled != cpus or not memory_mb // 2 < free <= memory_mb
            or not 0 < regions <= (256 << 10) // 40 or not 800 <= width <= 4096 or not 600 <= height <= 4096):
        raise ValueError("Unexpected UEFI hardware report.")
    print(f"PASS UEFI {enabled}/{total} CPUs, {free} MiB free, {regions} memory regions, {nvme} NVMe interfaces, {width}x{height} GOP")
    return width, height


def load_image(rejected, kernel, report):
    # Only fixed outputs of the M11 target may enter the ISO.
    esp = BUILD / ("rejected-esp.img" if rejected else "signed-esp.img")
    loader = BUILD / ("reject.efi" if rejected else "loader.efi")
    if (esp.is_symlink() or esp.stat().st_size != ESP_SIZE or loader.is_symlink()
            or not 0 < loader.stat().st_size < 8 << 20):
        raise ValueError("Rebuild signed_boot before preparing the research ISO.")
    image, app = esp.read_bytes(), loader.read_bytes()
    # firmware/fat.rs places /EFI/BOOT/BOOTX64.EFI at FAT16 cluster four.
    entry = image[163 * 512 + 64:163 * 512 + 96]
    start = 165 * 512
    if (entry[:11] != b"BOOTX64 EFI" or struct.unpack_from("<HI", entry, 26) != (4, len(app))
            or not app.startswith(b"MZ") or kernel not in app or image[start:start + len(app)] != app
            or image.count(b"\0", start + len(app)) != len(image) - start - len(app)):
        raise ValueError(f"{esp.name} does not match the M11 build outputs.")
    return iso_image(with_report(image, report) if report is not None else image)


def boot(work, rejected, digest, cpus=1, memory_mb=1024):
    """Start OVMF in a fresh process with one read-only IDE CD and no disks."""
    trace = work / "boot.log"
    trace.write_bytes(b"")
    command = [EMULATOR, "-L", QEMU / "share/qemu", "-L", QEMU / "share/seabios",
               "-machine", "q35", "-accel", "tcg", "-smp", str(cpus), "-m", str(memory_mb),
               "-nodefaults", "-nic", "none", "-display", "none", "-device", "VGA",
               "-bios", "firmware.fd", "-no-reboot", "-S", "-qmp", "stdio",
               "-drive", "if=none,id=cd,media=cdrom,format=raw,readonly=on,file=boot.iso",
               "-device", "ide-cd,drive=cd,bootindex=1",
               "-chardev", "file,id=trace,path=boot.log", "-device", "isa-debugcon,iobase=0x402,chardev=trace",
               "-device", "isa-debug-exit,iobase=0xf4,iosize=4"]
    env = dict(os.environ, LD_LIBRARY_PATH=str(QEMU / "lib/x86_64-linux-gnu"))
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          bufsize=0, cwd=work, env=env) as vm:
        try:
            if "QMP" not in qmp_reply(vm):
                raise RuntimeError("Missing QEMU greeting.")
            qmp(vm, "qmp_capabilities")
            drives = qmp(vm, "query-block")
            if (len(drives) != 1 or drives[0]["device"] != "cd"
                    or not drives[0]["removable"] or not drives[0]["inserted"]["ro"]):
                raise RuntimeError("Expected only a read-only CD device.")
            qmp(vm, "cont")
            deadline = time.monotonic() + 40
            while True:
                # Read the final trace after observing the rejected guest exit.
                finished = vm.poll() is not None
                log = trace.read_text(errors="replace")
                if finished or "XSX PASS" in log:
                    break
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"CD boot timed out. Last output: {log[-400:]}")
                time.sleep(0.1)
            width, height = check_report(log, cpus, memory_mb)
            if rejected:
                if (vm.returncode != 5 or "BLOCKED: invalid kernel signature" not in log
                        or "M11 kernel entry" in log or "XSX PASS" in log):
                    raise RuntimeError("The rejected CD failed the negative boot test.")
                print("PASS rejected CD stopped before kernel entry (exit 5)", flush=True)
            else:
                if vm.returncode is not None or "BLOCKED:" in log:
                    raise RuntimeError("The signed CD failed to boot.")
                qmp(vm, "screendump", filename="screen.ppm", format="ppm")
                frame = (work / "screen.ppm").read_bytes()
                verify("M11", log, digest, frame)
                if frame.split(b"\n", 2)[1] != f"{width} {height}".encode("ascii"):
                    raise ValueError("UEFI GOP dimensions do not match the verified display.")
                print("PASS signed CD, M11 entry, ExitBootServices, INT3 and display", flush=True)
            return log
        finally:
            if vm.poll() is None:
                try:
                    vm.stdin.write(b'{"execute":"quit"}\n')
                    vm.wait(timeout=4)
                except (BrokenPipeError, subprocess.TimeoutExpired):
                    vm.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dry-run", action="store_true", help="Check inputs and ISO layout without writing")
    args = parser.parse_args()
    if sys.platform != "linux" or not EMULATOR.is_file() or not OVMF.is_file():
        parser.error("Run under WSL Ubuntu with the existing lab QEMU and OVMF.")
    kernel_path = BUILD / "lab-kernel.efi"
    if kernel_path.is_symlink() or not 0 < kernel_path.stat().st_size < 8 << 20:
        raise ValueError("Expected a locally built M11 kernel.")
    kernel = kernel_path.read_bytes()
    digest = hashlib.sha256(kernel).hexdigest().upper()
    report = compile_uefi(args.dry_run)
    rejected = load_image(True, kernel, report)
    image = load_image(False, kernel, report)
    output = BUILD / f"{NAME}.iso"
    if args.dry_run:
        print(f"Checked both ISO layouts in memory, {len(image)} bytes each.")
        print(f"Would test both CDs and publish only the signed image to {output}")
        return

    with tempfile.TemporaryDirectory(prefix="xsx-iso-") as temp:
        work = Path(temp)
        (work / "firmware.fd").write_bytes(OVMF.read_bytes().rjust(4 << 20, b"\xff"))
        cd = work / "boot.iso"
        cd.write_bytes(rejected)
        negative = boot(work, True, digest, cpus=2, memory_mb=1536)
        cd.write_bytes(image)
        trace = boot(work, False, digest)
        checksum = hashlib.sha256(image).hexdigest()
        if cd.read_bytes() != image:
            raise ValueError("CD image changed during the boot test.")
        # Never expose a partially written ISO.
        with tempfile.TemporaryDirectory(dir=BUILD, prefix="m11-iso-") as staging:
            dest = Path(staging)
            (dest / output.name).write_bytes(image)
            (dest / f"{NAME}.iso.sha256").write_text(f"{checksum}  {output.name}\n", encoding="ascii")
            (dest / f"{NAME}.log").write_text(f"Rejected CD\n{negative}\nSigned CD\n{trace}", encoding="utf-8")
            (dest / f"{NAME}.ppm").write_bytes((work / "screen.ppm").read_bytes())
            for path in list(dest.iterdir()):
                path.replace(BUILD / path.name)
        print(f"Published {output}\nSHA-256 {checksum}")


if __name__ == "__main__":
    main()

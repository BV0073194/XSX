"""Inventory the Windows host and suggest an x86-64 Workstation guest size."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


SOURCE = Path(__file__).with_suffix(".rs").resolve()
EXE = SOURCE.parents[1] / "build/xsx_resources.exe"
HIDDEN = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def _recommend(info):
    if (not isinstance(info, dict) or set(info) != {"logical_cpus", "total_mb", "available_mb", "whp"}
            or type(info["whp"]) is not bool
            or any(type(info[k]) is not int for k in ("logical_cpus", "total_mb", "available_mb"))
            or info["logical_cpus"] < 1 or info["total_mb"] < 1
            or not 0 <= info["available_mb"] <= info["total_mb"]):
        raise ValueError("Invalid host inventory.")
    cpus, free = info["logical_cpus"], info["available_mb"]
    # Leave at least a logical CPU when possible. Use at most half of installed
    # memory, retaining at least 2 GiB and a quarter of free RAM for the host.
    threads = min(8, max(1, cpus - max(1, cpus // 4)))
    budget = min(16384, info["total_mb"] // 2, free - max(2048, free // 4))
    return dict(info, recommended_cpus=threads,
                recommended_mb=budget // 256 * 256 if budget >= 512 else 0)


def _windows_inventory():
    """Keep direct source launches usable before the first native build."""
    if sys.platform != "win32":
        raise OSError("Windows host inventory requires Windows.")
    u32, u64 = ctypes.c_uint32, ctypes.c_uint64

    class Memory(ctypes.Structure):
        _fields_ = [("length", u32), ("load", u32), ("total", u64), ("free", u64), ("other", u64 * 5)]

    kernel = ctypes.WinDLL("kernel32.dll", winmode=0x800, use_last_error=True)
    kernel.GetActiveProcessorCount.argtypes = [ctypes.c_uint16]
    kernel.GetActiveProcessorCount.restype = u32
    kernel.GlobalMemoryStatusEx.argtypes = [ctypes.POINTER(Memory)]
    mem = Memory(ctypes.sizeof(Memory))
    count = kernel.GetActiveProcessorCount(0xffff)
    if not count or not kernel.GlobalMemoryStatusEx(ctypes.byref(mem)):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        query = ctypes.WinDLL("WinHvPlatform.dll", winmode=0x800).WHvGetCapability
        query.argtypes = [u32, ctypes.POINTER(u32), u32, ctypes.POINTER(u32)]
        query.restype = ctypes.c_int32
        present, written = u32(), u32()
        whp = (query(0, ctypes.byref(present), 4, ctypes.byref(written)) >= 0
               and written.value == 4 and bool(present.value))
    except (AttributeError, OSError):
        whp = False
    return dict(logical_cpus=count, total_mb=mem.total >> 20, available_mb=mem.free >> 20, whp=whp)


def detect():
    """Return a fresh inventory. Zero recommended memory means insufficient headroom."""
    if not EXE.is_file():
        return _recommend(_windows_inventory())
    try:
        result = subprocess.run([str(EXE)], capture_output=True, check=True, timeout=5, creationflags=HIDDEN)
    except subprocess.SubprocessError as exc:
        raise OSError("Windows host inventory failed.") from exc
    return _recommend(json.loads(result.stdout))


def guest_size(cpus=None, memory_mb=None):
    """Apply defaults only to unspecified settings, then check current capacity."""
    host = detect()
    if not host["whp"]:
        raise RuntimeError("Windows Hypervisor Platform is unavailable for this VM.")
    if cpus is None:
        cpus = host["recommended_cpus"]
    if memory_mb is None:
        memory_mb = host["recommended_mb"]
        if not memory_mb:
            raise ValueError("Insufficient available memory for the recommended configuration.")
    if (type(cpus) is not int or not 1 <= cpus <= 64 or
            type(memory_mb) is not int or not 512 <= memory_mb <= 262144):
        raise ValueError("Invalid VM processor count or memory.")
    if cpus > host["logical_cpus"]:
        raise ValueError(f"Requested {cpus} vCPUs. Host has {host['logical_cpus']} logical CPUs.")
    if memory_mb > host["available_mb"]:
        raise ValueError(f"Requested {memory_mb} MiB. Host has {host['available_mb']} MiB available.")
    return cpus, memory_mb


def build(*, dry_run=False):
    rustc = shutil.which("rustc")
    if not rustc or not SOURCE.is_file() or sys.platform != "win32":
        raise OSError("The resource helper needs Windows, rustc and tools/resource_profile.rs.")
    args = [rustc, "--edition=2021", "-C", "opt-level=2", "-C", "debuginfo=0",
            "--crate-name", "xsx_resources", str(SOURCE), "-o"]
    if dry_run:
        return {"source": str(SOURCE), "compiler": rustc, "output": str(EXE)}
    EXE.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="xsx-resources-", dir=EXE.parent) as folder:
        output = Path(folder) / EXE.name
        subprocess.run([*args, str(output)], check=True, timeout=120, creationflags=HIDDEN)
        os.replace(output, EXE)
    return detect()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true", help="Build the local Rust helper, then detect.")
    parser.add_argument("--dry-run", action="store_true", help="Check prerequisites without writing files.")
    options = parser.parse_args()
    try:
        result = build(dry_run=options.dry_run) if options.build else detect()
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
    print(json.dumps(result))


if __name__ == "__main__":
    main()

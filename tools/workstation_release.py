"""Run the clean Workstation release sequence from the VS Code task."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TARGETS = ("ALL_BUILD", "trust_probe", "xvd_audit", "inspector", "recovery_tool", "firmware_boot",
           "recovery_firmware", "signed_boot", "platform_boot", "ssd_boot", "menu_boot", "inspector_boot")


def _cached_cmake():
    cache = ROOT / "build" / "CMakeCache.txt"
    if cache.is_file():
        try:
            for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
                if line.startswith("CMAKE_COMMAND:INTERNAL="):
                    candidate = Path(line.split("=", 1)[1].strip())
                    if candidate.is_file():
                        return str(candidate)
        except OSError:
            pass
    return None


def _vs_cmake():
    roots = []
    for env, flavor in (("ProgramFiles(x86)", "BuildTools"), ("ProgramFiles(x86)", "Community"),
                        ("ProgramFiles", "Community"), ("ProgramFiles", "BuildTools")):
        base = os.environ.get(env)
        if base:
            roots.append(Path(base) / "Microsoft Visual Studio" / "18" / flavor)
    for root in roots:
        candidate = root / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake" / "CMake" / "bin" / "cmake.exe"
        if candidate.is_file():
            return str(candidate)
    return None


def cmake_command():
    return _cached_cmake() or _vs_cmake() or shutil.which("cmake") or "cmake"


def commands():
    cmake = cmake_command()
    yield "configure", [cmake, "-S", ".", "-B", "build"]
    for target in TARGETS:
        cmd = [cmake, "--build", "build", "--config", "Release", "--target", target]
        if target == "ALL_BUILD":
            cmd.append("--clean-first")
        yield target, cmd
    yield "checks", ["pwsh", "-NoProfile", "-File", "tools/check.ps1"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    if args.dry_run:
        for _, command in commands():
            print(subprocess.list2cmdline(command))
        return 0
    log = ROOT / "build" / "workstation-release.log"
    log.parent.mkdir(exist_ok=True)
    with log.open("w", encoding="utf-8") as output:
        for label, command in commands():
            print(f"Running {label}", flush=True)
            print(subprocess.list2cmdline(command), file=output, flush=True)
            result = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT)
            print(f"{label} exit {result.returncode}", file=output, flush=True)
            if result.returncode:
                print(f"Failed {label}. See {log}", file=sys.stderr)
                return result.returncode
    print(f"Release checks passed. See {log}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

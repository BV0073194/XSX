"""Read the XVD v3 header from a standalone file or the local NTFS recovery image."""
from pathlib import Path
import json
import os
import struct
import subprocess
import sys

# Partial view of media.rs::verify_pages. Offsets in the signed body start at 0x200.
HEADER = struct.Struct("<512s8sII8xQ3552x")


def describe(page):
    if len(page) != HEADER.size:
        raise ValueError("Expected a complete 4096-byte header")
    signature, magic, flags, version, size = HEADER.unpack(page)
    if magic != b"msft-xvd" or version != 3:
        raise ValueError("Expected msft-xvd format version 3")
    return dict(magic=magic.decode(), format_version=version, flags=flags,
                virtual_bytes=size, signature_bytes=len(signature),
                signature_nonzero=any(signature),
                SignerKeyID="not defined by this layout", Issuer="not defined by this layout",
                signing_key_version="unknown", signature_verification="not performed")


def read(path):
    if path.suffix.lower() == ".xvd":
        with path.open("rb") as src:
            return src.read(HEADER.size)
    tool = Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"
    with subprocess.Popen([tool, "x", "-so", "-bd", str(path.resolve()),
                           r"$SystemUpdate\system.xvd"], stdout=subprocess.PIPE) as proc:
        try:
            return proc.stdout.read(HEADER.size)
        finally:
            # Stop extraction after the first page. No guest files written to disk.
            if proc.poll() is None:
                proc.terminate()


if __name__ == "__main__":
    source = Path(sys.argv[1]) if len(sys.argv)>1 else Path(__file__).resolve().parents[1]/"build/recovery.ntfs"
    print(json.dumps(describe(read(source)), indent=2))

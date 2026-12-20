"""Read-only inspection of a standalone virtual boot image. No loader or trust decisions."""
import hashlib
import os
import stat
import struct
from pathlib import Path


# https://xboxoneresearch.github.io/wiki/boot/vbi/#vbi-header
# Local interpretation of the published uint32 '1IBV' as a little-endian
# four-character code. No verified Series X sample is available.
_HEADER = struct.Struct("<4sIIIQQIII")
_ENTRY = struct.Struct("<II")
_TABLE_BYTES = 0xB8
_PREFIX_BYTES = _HEADER.size + _TABLE_BYTES


def _decode(prefix, length):
    if len(prefix) != _PREFIX_BYTES:
        raise ValueError("Truncated VBI header or directory table")
    magic, version, headers, image, base, trampoline, data, flags, count = _HEADER.unpack_from(prefix)
    if magic != b"VBI1":
        raise ValueError("Expected a standalone VBI1 file under the little-endian research profile")
    if headers < _PREFIX_BYTES or not image or headers + image != length:
        raise ValueError("VBI header and image sizes do not describe the complete file")
    if not headers <= data < length:
        raise ValueError("VBI data offset outside the image")
    if count > _TABLE_BYTES // _ENTRY.size:
        raise ValueError("VBI directory count exceeds the 23 available slots")

    # Treat offsets as file-relative for bounds checks only. Never seek to
    # these offsets or use either address to map, load or execute the file.
    entries = []
    for index in range(count):
        offset, size = _ENTRY.unpack_from(prefix, _HEADER.size + index * _ENTRY.size)
        if (offset or size) and (not size or offset < _PREFIX_BYTES or offset + size > length):
            raise ValueError(f"Invalid VBI directory range at index {index}")
        entries.append({"offset": offset, "size": size})
    return {
        "profile": "VBI1 little-endian, file-relative offsets",
        "minimum_version": version, "header_bytes": headers, "image_bytes": image,
        "base_physical_address": f"0x{base:016X}", "trampoline_virtual_address": f"0x{trampoline:016X}",
        "data_offset": data, "flags": f"0x{flags:08X}", "directories": entries,
        "file_bytes": length,
    }


def _read_block(stream, limit):
    block = stream.read(limit)
    if not isinstance(block, bytes) or len(block) > limit:
        raise ValueError("Invalid VBI stream response")
    return block


def inspect_stream(stream, length):
    """Inspect one complete, bounded VBI from a possibly non-seekable binary stream."""
    if type(length) is not int or length < _PREFIX_BYTES:
        raise ValueError("Truncated VBI header or directory table")
    prefix = bytearray()
    while len(prefix) < _PREFIX_BYTES:
        block = _read_block(stream, _PREFIX_BYTES - len(prefix))
        if not block:
            raise ValueError("Truncated VBI header or directory table")
        prefix.extend(block)
    report = _decode(prefix, length)
    digest = hashlib.sha256(prefix)
    remaining = length - len(prefix)
    while remaining:
        block = _read_block(stream, min(remaining, 1024 * 1024))
        if not block:
            raise ValueError("Truncated VBI while reading")
        remaining -= len(block)
        digest.update(block)
    if _read_block(stream, 1):
        raise ValueError("Unexpected data after the VBI")
    report["sha256"] = digest.hexdigest()
    report["scope"] = "Structure only. OS identity, publisher trust and Home entry remain unverified."
    return report


def inspect(path):
    """Parse a fixed prefix and hash the same open file using bounded reads."""
    path = Path(path)
    if not path.is_file():
        raise ValueError(f"Expected a regular standalone VBI file at {path}")
    with path.open("rb") as stream:
        start = os.fstat(stream.fileno())
        if not stat.S_ISREG(start.st_mode):
            raise ValueError("Expected a regular VBI file")
        report = inspect_stream(stream, start.st_size)
        end = os.fstat(stream.fileno())
        if (start.st_size, start.st_mtime_ns) != (end.st_size, end.st_mtime_ns):
            raise ValueError("VBI changed during inspection")
    return report

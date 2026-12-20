"""Read-only OSU package metadata matched to one native recovery session."""
import hashlib
import struct
import zipfile


# Community XVD v3 content types. Both host names occur in this OSU family.
# https://github.com/tuxuser/py-durango-tools/blob/master/durango/fileformat/xvd.py
PACKAGES = {
    "host.xvd": (7, "Host OS"),
    "ScarlettHost.xvd": (7, "Host OS"),
    "system.xvd": (2, "System OS"),
    "updater.xvd": (12, "Offline updater"),
}


def inspect(archive, events, *, complete=False):
    """Match boot packages, or every recovery member before a provider request."""
    records = {}
    boot_names = {name.casefold(): name for name in PACKAGES}
    for event in events:
        name = event["subject"].casefold()
        if event["kind"] != "media.integrity" or (not complete and name not in boot_names):
            continue
        if (name in records or event["status"] != "MediaVerified" or not name.endswith(".xvd")
                or "/" in name or "\\" in name):
            raise ValueError(f"Ambiguous or failed integrity for {name}")
        records[name] = event["evidence"]
    missing = boot_names.keys() - records.keys()
    if missing:
        raise ValueError("Missing session evidence for " + ", ".join(sorted(missing)))

    results = {}
    with zipfile.ZipFile(archive) as source:
        members = {}
        directory_seen = False
        for member in source.infolist():
            # ZipInfo.filename can normalize separators or truncate at a NUL.
            raw = member.orig_filename
            if raw == "$SystemUpdate/" and not directory_seen and member.file_size == 0:
                directory_seen = True
                continue
            folder, _, leaf = member.filename.replace("\\", "/").rpartition("/")
            name = leaf.casefold()
            if not complete and name not in boot_names:
                continue
            if (name not in records or name in members or folder != "$SystemUpdate"
                    or raw != "$SystemUpdate/" + leaf):
                raise ValueError(f"Unexpected or duplicate archive member for {name}")
            members[name] = member

        missing = records.keys() - members.keys()
        if missing:
            name = min(missing)
            raise ValueError(f"Missing {boot_names.get(name, name)} from archive")
        # Each package is read once. Only the four known boot packages have
        # header profiles here, even when the complete inventory is required.
        for name, record in records.items():
            filename = boot_names.get(name, name)
            member = members[name]
            size = member.file_size
            if (type(record.get("bytes")) is not int or size != record["bytes"]
                    or size % 4096 or not 4 * 4096 <= size <= 2 << 30):
                raise ValueError(f"Invalid or mismatched file size for {filename}")
            with source.open(member) as stream:
                page = stream.read(4096)
                digest = hashlib.sha256(page)
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(block)
            if digest.hexdigest() != record.get("sha256"):
                raise ValueError(f"Archive digest differs from session for {filename}")
            if name not in boot_names:
                continue
            content_type, label = PACKAGES[filename]
            # Recognize only the recovery profile already checked by media.rs.
            if len(page) != 4096 or struct.unpack_from("<8sII", page, 0x200) != (b"msft-xvd", 1, 3):
                raise ValueError(f"Unsupported XVD header for {filename}")
            kind, role, embedded, user_bytes = struct.unpack_from("<4I", page, 0x280)
            if (kind, role, embedded) != (1, content_type, 0) or user_bytes > size - 3 * 4096:
                raise ValueError(f"Unexpected content type or layout for {filename}")
            results[filename] = {"content_type": label, "user_data_bytes": user_bytes}
            if filename == "system.xvd":
                # UserDataHash is at signed-body offset 0x16c in XVDStructs.cs.
                # It is unauthenticated here, even when the recorded file matches.
                field = page[0x36C:0x38C]
                results[filename]["file_bytes"] = size
                results[filename]["sha256"] = digest.hexdigest()
                results[filename]["user_data_hash"] = field.hex() if any(field) else None
    return {name: results[name] for name in PACKAGES}


def compare_vbi(archive, events, report):
    """Compare two literal fields, retaining all four existing archive checks."""
    return compare_fields(inspect(archive, events)["system.xvd"], report)


def compare_fields(system, report):
    """Compare against metadata from a previously matched package."""
    if report["file_bytes"] != system["user_data_bytes"]:
        raise ValueError("VBI size differs from the system.xvd user-data length")
    if not system["user_data_hash"]:
        raise ValueError("No user-data hash recorded in the system.xvd header")
    if report["sha256"] != system["user_data_hash"]:
        raise ValueError("VBI SHA-256 differs from the system.xvd UserDataHash field")
    return "File length and SHA-256 equal the system.xvd user-data fields. Publisher trust remains unverified."


def summary(archive, events):
    packages = inspect(archive, events)
    lines = ["Matched recovery files by size and SHA-256"]
    for name, info in packages.items():
        lines.append(f"{name}    {info['content_type']}    {info['user_data_bytes']:,} user-data bytes")
    field = "present" if packages["system.xvd"]["user_data_hash"] else "absent"
    lines.append(f"system.xvd UserDataHash {field}. SystemOS VBI unconfirmed.")
    lines.append("Header metadata only. Boot image contents, publisher and Home entry remain unverified.")
    return "\n".join(lines)

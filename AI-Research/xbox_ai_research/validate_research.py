from pathlib import Path
import json
import struct
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent
MANIFEST_PATH = ROOT / "manifest.json"


def _resolve_xml_path(manifest: dict) -> Path:
    candidates: list[Path] = []
    fork_file = manifest.get("fork_file")
    if isinstance(fork_file, str) and fork_file.strip():
        rel = Path(fork_file)
        # manifest paths are repo-relative like "xbox_ai_research/xbox_research_master_v3.1.xml"
        if rel.parts and rel.parts[0] == ROOT.name:
            candidates.append(ROOT.parent / rel)
        candidates.append(ROOT / rel.name)
        candidates.append(ROOT.parent / rel)

    candidates.extend([
        ROOT / "xbox_research_master_v3.1.xml",
        ROOT / "xbox_research_fork_v3.1.xml",
    ])

    for path in candidates:
        if path.is_file():
            return path
    return candidates[0]


def main() -> int:
    if not MANIFEST_PATH.is_file():
        print(f"ERROR: Missing manifest: {MANIFEST_PATH}", file=sys.stderr)
        return 1

    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    xml_path = _resolve_xml_path(manifest)
    if not xml_path.is_file():
        print(f"ERROR: Research XML missing on disk: {xml_path}", file=sys.stderr)
        return 1

    tree = ET.parse(xml_path)
    root = tree.getroot()

    # Validate XML well-formedness across indexed files if present
    for rel in manifest.get("indexed_files", []):
        candidate = ROOT.parent / rel
        if candidate.is_file() and candidate.suffix.lower() == ".xml":
            ET.parse(candidate)

    layers = root.findall("layer")
    if layers:
        orders = [int(layer.attrib.get("order", "0")) for layer in layers]
        if orders != sorted(orders) or not orders:
            print("ERROR: Unexpected layer ordering:", orders, file=sys.stderr)
            return 1

    version = root.attrib.get("version", "")
    expected_version = manifest.get("fork_version") or manifest.get("schema_version") or ""
    if manifest.get("fork_version") and manifest.get("fork_version") != version:
        print(
            f"ERROR: manifest fork_version ({manifest.get('fork_version')}) != XML version ({version})",
            file=sys.stderr,
        )
        return 1

    print(
        f"OK: {xml_path.name} (root={root.tag}, version={version or 'n/a'}, layers={len(layers)}) "
        f"verified against {MANIFEST_PATH.name} (schema={expected_version or 'n/a'})"
    )
    return 0


def check_clip_idx_size(blob_len: int) -> dict:
    if blob_len < 36 or (blob_len - 36) % 84 != 0:
        return {"valid_shape": False, "blob_len": blob_len}
    count = (blob_len - 36) // 84
    return {"valid_shape": True, "count": count, "expected_len": 4 + 84 * count + 32}


def inspect_bootanim_header(header12: bytes) -> dict:
    magic, section_index, section_size = struct.unpack("<III", header12[:12])
    return {
        "magic_u32": f"0x{magic:08X}",
        "section_index": section_index,
        "section_size": section_size,
    }


if __name__ == "__main__":
    raise SystemExit(main())

"""Read-only OSU1 header comparison. Never grants publisher trust or boot permission."""
import argparse
import hashlib
import json
import struct
import zipfile
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

from m25.header import describe

# Community reference only, not a Microsoft trust anchor.
# https://github.com/emoose/xvdtool/blob/master/LibXboxOne/Keys/DurangoKeys.cs
GREEN_XVD = "618c5fb1193040af8bc1c0199b850b4b5c42e43ce388129180284e4ef0b18082"
CNG = struct.Struct("<4sIIIII")


def public_key(data):
    if data.startswith(b"RSA1"):
        if len(data) < CNG.size:
            raise ValueError("Truncated RSA public key")
        magic, bits, size, modulus, p, q = CNG.unpack_from(data)
        if (bits != 4096 or modulus != 512 or p or q or not 1 <= size <= 8
                or len(data) != CNG.size + size + modulus):
            raise ValueError("Expected a CNG RSA-4096 public blob")
        exponent = int.from_bytes(data[CNG.size:-512], "big")
        key = rsa.RSAPublicNumbers(exponent, int.from_bytes(data[-512:], "big")).public_key()
    elif data.startswith(b"-----BEGIN"):
        key = serialization.load_pem_public_key(data)
    else:
        key = serialization.load_der_public_key(data)
    if not isinstance(key, rsa.RSAPublicKey) or key.key_size != 4096:
        raise ValueError("Expected an RSA-4096 public key")
    numbers = key.public_numbers()
    exponent = numbers.e.to_bytes((numbers.e.bit_length() + 7) // 8, "big")
    if len(exponent) > 8:
        raise ValueError("Unsupported RSA exponent")
    blob = CNG.pack(b"RSA1", 4096, len(exponent), 512, 0, 0) + exponent + numbers.n.to_bytes(512, "big")
    return key, hashlib.sha256(blob).hexdigest()


def compare(page, key):
    if not describe(page)["signature_nonzero"]:
        return "MissingSignature"
    if key is None:
        return "Unchecked"
    # Same single profile as xvd_signature.hpp. No fallback on failure.
    pss = padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32)
    try:
        key.verify(page[:512], page[512:], pss, hashes.SHA256())
    except InvalidSignature:
        return "Mismatch"
    return "Match"


def audit(path, key=None, *, digests=None):
    results = {}
    with zipfile.ZipFile(path) as archive:
        for member in archive.infolist():
            if not member.filename.lower().endswith(".xvd"):
                continue
            folder, _, name = member.filename.rpartition("/")
            if folder != "$SystemUpdate" or "\\" in name or name.casefold() in results:
                raise ValueError("Unexpected or duplicate XVD member")
            with archive.open(member) as source:
                page = source.read(4096)
                results[name.casefold()] = compare(page, key)
                if digests is not None:
                    digest = hashlib.sha256(page)
                    for chunk in iter(lambda: source.read(1024 * 1024), b""):
                        digest.update(chunk)
                    digests[name.casefold()] = digest.hexdigest()
    if len(results) != 46 or not {"system.xvd", "updater.xvd", "scarletthost.xvd"} <= results.keys():
        raise ValueError("Expected the 46-file OSU1 inventory including all three core XVDs")
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--include-digests", action="store_true", help="Hash complete XVDs for inventory comparison")
    parser.add_argument("--public-key", type=Path, help="RSA-4096 public key in CNG, PEM or DER format")
    args = parser.parse_args()
    key = fingerprint = None
    if args.public_key:
        with args.public_key.open("rb") as stream:
            data = stream.read(16385)
        if len(data) > 16384:
            parser.error("Public key file too large")
        key, fingerprint = public_key(data)
    digests = {} if args.include_digests else None
    results = audit(args.archive, key, digests=digests)
    matched = list(results.values()).count("Match")
    print(json.dumps(dict(cng_sha256=fingerprint, community_fingerprint_match=(
        fingerprint == GREEN_XVD if key else None), publisher_trusted=False,
        matched=matched, headers=results, **({"sha256": digests} if digests is not None else {})), indent=2))
    # Exit 0 means every signature matched the supplied key, never publisher trust.
    if any(value in ("MissingSignature", "Mismatch") for value in results.values()):
        return 1
    return 0 if matched == len(results) else 2


if __name__ == "__main__":
    raise SystemExit(main())

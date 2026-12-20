"""Run under Ubuntu WSL using python3 -B -m unittest -v m28.test_signature_audit."""
import io
import unittest
import zipfile
from hashlib import sha256

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

from m28.signature_audit import audit, compare, public_key


class SignatureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        signer = rsa.generate_private_key(public_exponent=65537, key_size=4096)
        cls.key = signer.public_key()
        body = b"msft-xvd" + bytes(4) + b"\x03" + bytes(3571)
        pss = padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32)
        cls.page = signer.sign(body, pss, hashes.SHA256()) + body

    def test_public_encodings(self):
        n = self.key.public_numbers().n
        cng = bytes.fromhex("52534131 00100000 03000000 00020000 00000000 00000000 010001")
        cng += n.to_bytes(512, "big")
        fmt = serialization.PublicFormat.SubjectPublicKeyInfo
        for data in (cng, self.key.public_bytes(serialization.Encoding.PEM, fmt),
                     self.key.public_bytes(serialization.Encoding.DER, fmt)):
            key, fingerprint = public_key(data)
            self.assertEqual(fingerprint, sha256(cng).hexdigest())
            self.assertEqual(compare(self.page, key), "Match")
        for invalid in (cng[:-1], cng + b"x", b"RSA1", bytes(32)):
            with self.assertRaises(ValueError):
                public_key(invalid)

    def test_rejects_wrong_key_and_modified_data(self):
        wrong = rsa.generate_private_key(public_exponent=65537, key_size=4096).public_key()
        self.assertEqual(compare(self.page, wrong), "Mismatch")
        for offset in (0, 511, 576, 4095):
            damaged = bytearray(self.page)
            damaged[offset] ^= 1
            self.assertEqual(compare(bytes(damaged), self.key), "Mismatch")
        with self.assertRaises(ValueError):
            compare(self.page[:-1], self.key)

    def test_missing_evidence(self):
        self.assertEqual(compare(self.page, None), "Unchecked")
        self.assertEqual(compare(bytes(512) + self.page[512:], self.key), "MissingSignature")

    def inventory(self):
        names = ["System.XVD", "updater.xvd", "ScarlettHost.xvd"]
        names.extend(f"fixture-{i}.xvd" for i in range(43))
        # The same signed header on distinct payloads must yield distinct file hashes.
        return {name: self.page + name.encode("ascii") for name in names}

    @staticmethod
    def make_zip(files):
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for name, contents in files.items():
                archive.writestr("$SystemUpdate/" + name, contents)
        stream.seek(0)
        return stream

    def test_audit_binds_header_results_to_complete_files(self):
        files = self.inventory()
        files["updater.xvd"] += bytes(1024 * 1024) + b"last byte"
        files["fixture-0.xvd"] = bytes(512) + self.page[512:]
        report = {}
        results = audit(self.make_zip(files), self.key, digests=report)
        expected = {name.casefold(): sha256(data).hexdigest() for name, data in files.items()}
        self.assertEqual(report, expected)
        statuses = dict.fromkeys(expected, "Match")
        statuses["fixture-0.xvd"] = "MissingSignature"
        self.assertEqual(results, statuses)
        self.assertEqual(audit(self.make_zip(files), self.key), statuses)

    def test_audit_rejects_incomplete_or_duplicate_inventory(self):
        files = self.inventory()
        del files["System.XVD"]
        with self.assertRaisesRegex(ValueError, "46-file"):
            audit(self.make_zip(files), self.key, digests={})
        files["other.xvd"] = self.page
        with self.assertRaisesRegex(ValueError, "core XVDs"):
            audit(self.make_zip(files), self.key, digests={})
        files["UPDATER.XVD"] = self.page
        with self.assertRaisesRegex(ValueError, "duplicate"):
            audit(self.make_zip(files), self.key, digests={})

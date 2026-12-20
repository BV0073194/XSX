"""Exercise the Windows Tk viewer and its real Ubuntu WSL signature audit."""
import hashlib
import json
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from m28 import monitor


def make_fixture(folder):
    # Only the synthetic 4096-byte page and public PEM leave the signing process.
    sample = subprocess.check_output(
        ["wsl.exe", "-d", "Ubuntu", "--exec", "python3", "-B", "-"],
        timeout=60, input=b"""
import sys
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

signer = rsa.generate_private_key(public_exponent=65537, key_size=4096)
body = b"msft-xvd" + bytes(4) + bytes([3]) + bytes(3571)
pss = padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32)
sys.stdout.buffer.write(signer.sign(body, pss, hashes.SHA256()) + body)
sys.stdout.buffer.write(signer.public_key().public_bytes(
    serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo))
""")
    page = sample[:4096]
    key = folder / "public key.pem"
    key.write_bytes(sample[4096:])
    archive = folder / "signed sample.zip"
    events = folder / "events.jsonl"
    records = []
    names = ["System.XVD", "updater.xvd", "ScarlettHost.xvd"]
    names.extend(f"fixture-{i}.xvd" for i in range(43))
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as output:
        for name in names:
            data = page + name.encode("ascii")
            if name == "updater.xvd":
                data = data[:576] + b"\x01" + data[577:]  # Changed signed body.
            elif name == "ScarlettHost.xvd":
                data = bytes(512) + data[512:]  # Absent signature.
            output.writestr("$SystemUpdate/" + name, data)
            if name == "fixture-0.xvd":
                data += b"different inventory payload"  # Same header, different file.
            event = dict(seq=len(records) + 1, time="2026-01-01T00:00:00Z",
                         subject=name.lower(), kind="media.integrity", status="MediaVerified",
                         reason="", evidence={"sha256": hashlib.sha256(data).hexdigest()})
            records.append(event)
            records.append(dict(event, seq=len(records) + 1, kind="media.signature",
                                status="SignatureUnchecked", reason="no_publisher_key",
                                evidence={"severity": "warning"}))
    events.write_text("\n".join(map(json.dumps, records)), encoding="utf-8")
    return events, archive, key


class SignatureViewerTests(unittest.TestCase):
    def test_signed_archive_through_wsl_and_tk(self):
        tmp = tempfile.TemporaryDirectory(prefix="M28 viewer ")
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        events, archive, key = make_fixture(folder)
        original = events.read_bytes()
        controls = folder / "synthetic.jsonl"
        controls.write_bytes(original)  # Identical subjects must stay isolated.

        window = monitor.tk.Tk()
        self.addCleanup(window.destroy)
        window.withdraw()
        errors = []
        window.report_callback_exception = lambda typ, exc, tb: errors.append(exc.with_traceback(tb))
        argv = ["monitor.py", str(events), "--archive", str(archive), "--public-key", str(key)]
        with (patch.object(sys, "argv", argv), patch.object(monitor, "SYNTHETIC", controls),
              patch.object(monitor.tk, "Tk", return_value=window), patch.object(window, "mainloop")):
            monitor.main()
            toolbar, notebook, footer = window.winfo_children()
            refresh = next(w for w in toolbar.winfo_children()
                           if isinstance(w, monitor.ttk.Button) and w.cget("text") == "Refresh")
            real, synthetic = [tab.winfo_children()[0] for tab in notebook.winfo_children()]

            def wait_for_audit():
                deadline = time.monotonic() + 60
                while refresh.instate(["disabled"]) and not errors:
                    self.assertLess(time.monotonic(), deadline, "WSL signature audit timed out")
                    window.update()
                    time.sleep(0.01)
                if errors:
                    raise errors[0]

            def signatures(tree):
                self.assertEqual(len(tree.get_children()), 46)
                return {tree.set(i, "Subject"): tree.set(i, "Signature") for i in tree.get_children()}

            wait_for_audit()
            self.assertIn("Publisher trust unverified", footer.cget("text"))
            expected = {f"fixture-{i}.xvd": "Match" for i in range(43)}
            expected.update({"system.xvd": "Match", "updater.xvd": "Mismatch",
                             "scarletthost.xvd": "MissingSignature", "fixture-0.xvd": "SourceMismatch"})
            recorded = dict.fromkeys(expected, "SignatureUnchecked")
            self.assertEqual(signatures(real), expected)
            self.assertEqual(signatures(synthetic), recorded)

            key.write_bytes(b"invalid public key")
            refresh.invoke()
            wait_for_audit()
            self.assertIn("Signature audit failed", footer.cget("text"))
            self.assertEqual(signatures(real), recorded)
            self.assertEqual(signatures(synthetic), recorded)
            self.assertEqual(events.read_bytes(), original)
            self.assertEqual(controls.read_bytes(), original)

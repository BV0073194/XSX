import hashlib
import io
import json
import struct
import sys
import tempfile
import time
import unittest
import zipfile
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

from m28 import boot_inventory, monitor


class BootInventoryTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.archive = Path(temp.name) / "fixture.zip"
        self.log = Path(temp.name) / "events.jsonl"
        self.files = {}
        for name, role in (("host.xvd", 7), ("ScarlettHost.xvd", 7), ("SYSTEM.XVD", 2), ("updater.xvd", 12)):
            data = bytearray(4 * 4096)
            struct.pack_into("<8sII", data, 0x200, b"msft-xvd", 1, 3)
            struct.pack_into("<4I", data, 0x280, 1, role, 0, 4096 if role == 2 else 0)
            self.files[name] = data

    def records(self):
        return [dict(seq=i, time="2026-01-01T00:00:00Z", kind="media.integrity",
                     subject=name.lower(), status="MediaVerified", reason="",
                     evidence=dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest()))
                for i, (name, data) in enumerate(self.files.items(), 1)]

    def write_zip(self):
        with zipfile.ZipFile(self.archive, "w", compression=zipfile.ZIP_DEFLATED) as out:
            for name, data in self.files.items():
                out.writestr("$SystemUpdate/" + name, data)

    def test_headless_report_is_metadata_only(self):
        self.write_zip()
        log = "\n".join(map(json.dumps, self.records()))
        self.log.write_text(log)
        output = io.StringIO()
        args = ["monitor.py", str(self.log), "--boot-media", "--archive", str(self.archive)]
        with (patch.object(sys, "argv", args), patch.object(monitor.tk, "Tk", side_effect=AssertionError),
              redirect_stdout(output)):
            monitor.main()
        self.assertIn("system.xvd    System OS    4,096 user-data bytes", output.getvalue())
        self.assertIn("Home entry remain unverified", output.getvalue())
        self.assertEqual(self.log.read_text(), log)

    def test_mismatched_or_failed_evidence(self):
        records = self.records()
        self.files["SYSTEM.XVD"][-1] ^= 1
        self.write_zip()
        with self.assertRaisesRegex(ValueError, "digest"):
            boot_inventory.inspect(self.archive, records)
        records = self.records()
        for inputs in (records[:-1], records + records[:1],
                       [dict(records[0], status="IntegrityFailed"), *records[1:]],
                       [dict(records[0], evidence={}), *records[1:]]):
            with self.assertRaises(ValueError):
                boot_inventory.inspect(self.archive, inputs)

    def test_missing_duplicate_and_unexpected_paths(self):
        system = self.files.pop("SYSTEM.XVD")
        records = self.records() + [dict(subject="system.xvd", kind="media.integrity",
                                         status="MediaVerified", evidence={})]
        self.write_zip()
        with self.assertRaisesRegex(ValueError, "Missing system.xvd"):
            boot_inventory.inspect(self.archive, records)
        self.files["SYSTEM.XVD"] = system
        records = self.records()
        for leaf in ("system.xvd", "other/system.xvd", r"other\system.xvd"):
            self.files[leaf] = system
            self.write_zip()
            with self.assertRaisesRegex(ValueError, "Unexpected or duplicate"):
                boot_inventory.inspect(self.archive, records)
            del self.files[leaf]

    def test_bad_header_even_with_matching_digest(self):
        data = self.files["SYSTEM.XVD"]
        for position, value in ((0x200, 0), (0x208, 3), (0x20C, 4), (0x280, 0),
                                (0x284, 3), (0x288, 4096), (0x28C, 0xFFFFFFFF)):
            with self.subTest(position=position):
                saved = data[position:position+4]
                struct.pack_into("<I", data, position, value)
                self.write_zip()
                with self.assertRaises(ValueError):
                    boot_inventory.inspect(self.archive, self.records())
                data[position:position+4] = saved

    def test_platform_dialog_rechecks_the_archive(self):
        self.write_zip()
        self.log.write_text("\n".join(map(json.dumps, self.records())))
        root = monitor.tk.Tk()
        self.addCleanup(root.destroy)
        root.withdraw()
        dialog = monitor.show_platform(root, self.log, self.archive)
        button = next(w for w in dialog.winfo_children() if isinstance(w, monitor.ttk.Button)
                      and w.cget("text") == "Check boot media")
        for expected in ("4,096 user-data bytes", "Boot media check failed"):
            button.invoke()
            deadline = time.monotonic() + 5
            while button.instate(["disabled"]):
                self.assertLess(time.monotonic(), deadline)
                root.update()
                time.sleep(0.01)
            labels = [w.cget("text") for w in dialog.winfo_children() if isinstance(w, monitor.tk.Label)]
            self.assertIn(expected, "\n".join(labels))
            self.files["host.xvd"][-1] ^= 1
            self.write_zip()

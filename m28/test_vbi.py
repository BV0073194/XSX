"""Inert standalone images and synthetic package headers. No external boot images required."""
import hashlib
import io
import json
import struct
import sys
import tempfile
import time
import unittest
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

from m28 import boot_inventory, monitor, vbi


def fixture():
    data = bytearray(4096)
    struct.pack_into("<4sIIIQQIII", data, 0, b"VBI1", 7, 256, 3840,
                     0x100000000, 0xFFFF800000002000, 256, 0xA2, 3)
    struct.pack_into("<6I", data, 0x2C, 256, 100, 0, 0, 4088, 8)
    data[-8:] = b"testdata"
    return data


class VbiTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        folder = Path(temp.name)
        self.image = folder / "standalone test.vbi"
        self.image.write_bytes(fixture())
        self.archive = folder / "fixture.zip"
        self.log = folder / "events.jsonl"

    def make_media(self, user_bytes=4096, field=None):
        if field is None:
            field = hashlib.sha256(fixture()).digest()
        packages = [("host.xvd", 7), ("ScarlettHost.xvd", 7), ("system.xvd", 2), ("updater.xvd", 12)]
        events = []
        with zipfile.ZipFile(self.archive, "w") as archive:
            for index, (name, role) in enumerate(packages, 1):
                data = bytearray(5 * 4096)
                struct.pack_into("<8sII", data, 0x200, b"msft-xvd", 1, 3)
                struct.pack_into("<4I", data, 0x280, 1, role, 0, user_bytes if role == 2 else 0)
                if role == 2:
                    data[0x36C:0x38C] = field
                archive.writestr("$SystemUpdate/" + name, data)
                events.append(dict(seq=index, time="2026-01-01T00:00:00Z", kind="media.integrity",
                                   subject=name, status="MediaVerified", reason="",
                                   evidence=dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())))
        self.log.write_text("\n".join(map(json.dumps, events)), encoding="utf-8")
        return events

    def cli(self, *options):
        output = io.StringIO()
        with (patch.object(sys, "argv", ["monitor.py", "--vbi", str(self.image), *map(str, options)]),
              patch.object(monitor.tk, "Tk", side_effect=AssertionError("GUI opened")),
              patch.object(monitor, "find_latest_events", side_effect=AssertionError("Unexpected log lookup")),
              redirect_stdout(output)):
            monitor.main()
        return json.loads(output.getvalue())

    def test_headless_structure_and_no_session_dependency(self):
        report = self.cli()
        self.assertEqual(report["minimum_version"], 7)
        self.assertEqual((report["header_bytes"], report["image_bytes"], report["file_bytes"]), (256, 3840, 4096))
        self.assertEqual(report["base_physical_address"], "0x0000000100000000")
        self.assertEqual(report["trampoline_virtual_address"], "0xFFFF800000002000")
        self.assertEqual((report["data_offset"], report["flags"]), (256, "0x000000A2"))
        self.assertEqual(report["directories"], [{"offset": 256, "size": 100}, {"offset": 0, "size": 0},
                                                 {"offset": 4088, "size": 8}])
        self.assertEqual(report["sha256"], hashlib.sha256(fixture()).hexdigest())
        self.assertIn("unverified", report["scope"])
        self.assertNotIn("system_xvd_comparison", report)
        self.assertEqual(self.image.read_bytes(), fixture())

    def test_missing_truncated_trailing_and_wrong_magic(self):
        with self.assertRaises(ValueError):
            vbi.inspect(self.log)
        for data in (b"", fixture()[:0xE3], fixture()[:-1], fixture() + b"x",
                     b"1IBV" + fixture()[4:], bytes(512) + b"msft-xvd" + bytes(3576)):
            self.image.write_bytes(data)
            with self.subTest(length=len(data)), self.assertRaises(ValueError):
                vbi.inspect(self.image)

    def test_size_data_offset_and_directory_bounds(self):
        for offset, values in [(8, (227, 3869)), (8, (4096, 0)), (8, (0xFFFFFFFF, 4097)),
                               (0x20, (255,)), (0x20, (4096,)), (0x28, (24,)), (0x28, (0xFFFFFFFF,)),
                               (0x2C, (1, 10)), (0x2C, (256, 0)), (0x2C, (0, 1)),
                               (0x3C, (4088, 9)), (0x3C, (0xFFFFFFF0, 32))]:
            data = fixture()
            struct.pack_into("<" + "I" * len(values), data, offset, *values)
            self.image.write_bytes(data)
            with self.subTest(offset=offset, values=values), self.assertRaises(ValueError):
                vbi.inspect(self.image)

    def test_last_slot_and_multiblock_digest(self):
        data = fixture() + bytes(1024 * 1024)
        struct.pack_into("<I", data, 12, len(data) - 256)
        struct.pack_into("<I", data, 0x28, 23)
        struct.pack_into("<II", data, 0xDC, len(data) - 1, 1)
        self.image.write_bytes(data)
        report = vbi.inspect(self.image)
        self.assertEqual(len(report["directories"]), 23)
        self.assertEqual(report["directories"][-1], {"offset": len(data) - 1, "size": 1})
        self.assertEqual(report["sha256"], hashlib.sha256(data).hexdigest())

    def test_comparison_is_literal_and_read_only(self):
        self.make_media()
        files = (self.image, self.log, self.archive)
        original = [path.read_bytes() for path in files]
        report = self.cli(self.log, "--boot-media", "--archive", self.archive)
        self.assertIn("Publisher trust remains unverified", report["system_xvd_comparison"])
        self.assertEqual([path.read_bytes() for path in files], original)
        self.assertEqual(set(self.log.parent.iterdir()), set(files))

    def test_rejects_wrong_size_missing_field_changed_file_and_stale_session(self):
        report = vbi.inspect(self.image)
        with self.assertRaisesRegex(ValueError, "size"):
            boot_inventory.compare_vbi(self.archive, self.make_media(4095), report)
        with self.assertRaisesRegex(ValueError, "No user-data hash"):
            boot_inventory.compare_vbi(self.archive, self.make_media(field=bytes(32)), report)
        events = self.make_media()
        self.image.write_bytes(fixture()[:-1] + b"X")
        with self.assertRaisesRegex(ValueError, "SHA-256 differs"):
            boot_inventory.compare_vbi(self.archive, events, vbi.inspect(self.image))
        events[0]["evidence"]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "Archive digest differs"):
            boot_inventory.compare_vbi(self.archive, events, report)

    def test_cli_errors_stop_without_a_report(self):
        self.make_media(field=b"!" * 32)
        for options in (("--once",), ("--public-key", "key"), ("--archive", self.archive), (self.log,),
                        (self.log, "--boot-media", "--archive", self.archive)):
            with self.subTest(options=options), redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as error:
                    self.cli(*options)
                self.assertEqual(error.exception.code, 2)

    def test_platform_inspector_cancel_compare_and_reject(self):
        self.make_media()
        original = self.log.read_bytes()
        root = monitor.tk.Tk()
        self.addCleanup(root.destroy)
        root.withdraw()
        platform = monitor.show_platform(root, self.log, self.archive)

        def button(parent, name):
            return next(w for w in parent.winfo_children()
                        if isinstance(w, monitor.ttk.Button) and w.cget("text") == name)

        def wait_for(window, text):
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline:
                root.update()
                if any(text in w.cget("text") for w in window.winfo_children() if isinstance(w, monitor.tk.Label)):
                    return
                time.sleep(0.01)
            self.fail(f"Did not see {text!r}")

        inspect = button(platform, "Inspect VBI…")
        with patch.object(monitor.filedialog, "askopenfilename", side_effect=["", str(self.image), str(self.image)]):
            inspect.invoke()
            self.assertFalse(any(isinstance(w, monitor.tk.Toplevel) for w in platform.winfo_children()))
            inspect.invoke()
            window = next(w for w in platform.winfo_children() if isinstance(w, monitor.tk.Toplevel))
            wait_for(window, "Structure only")
            compare = button(window, "Compare with system.xvd")
            compare.invoke()
            wait_for(window, "Publisher trust remains unverified")
            self.image.write_bytes(fixture()[:-1] + b"X")
            compare.invoke()
            wait_for(window, "selected image changed")
            window.destroy()
            self.image.write_bytes(b"short")
            inspect.invoke()
            window = next(w for w in platform.winfo_children() if isinstance(w, monitor.tk.Toplevel))
            wait_for(window, "Inspection failed")
            self.assertTrue(button(window, "Compare with system.xvd").instate(["disabled"]))
        self.assertEqual(self.log.read_bytes(), original)

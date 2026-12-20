"""SystemOS read boundary tests using synthetic containers and in-memory streams."""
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
from unittest.mock import Mock, patch

from m28 import monitor, system_vbi
from m28.test_vbi import fixture


class ShortReads(io.BytesIO):
    def read(self, size=-1):
        if not 0 < size <= 1024 * 1024:
            raise AssertionError("Expected bounded requests")
        return super().read(min(size, 67))


class SystemVbiTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.archive = self.folder / "update.zip"
        self.log = self.folder / "events.jsonl"
        self.data = bytes(fixture())
        self.provider = Mock(spec=system_vbi.SystemUserDataProvider)
        self.make_media()

    def make_media(self, length=4096, digest=None):
        names = {"host.xvd": 7, "ScarlettHost.xvd": 7, "system.xvd": 2, "updater.xvd": 12}
        names.update({f"other-{i}.xvd": 0 for i in range(42)})
        if digest is None:
            digest = hashlib.sha256(self.data).digest()
        events = []
        with zipfile.ZipFile(self.archive, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            for index, (name, role) in enumerate(names.items(), 1):
                data = bytearray(5 * 4096)
                struct.pack_into("<8sII", data, 0x200, b"msft-xvd", 1, 3)
                struct.pack_into("<4I", data, 0x280, 1, role, 0, length if role == 2 else 0)
                if role == 2:
                    data[0x36C:0x38C] = digest
                data[-1] = index
                archive.writestr("$SystemUpdate/" + name, data)
                events.append(dict(seq=index, time="2026-01-01T00:00:00Z", kind="media.integrity",
                                   subject=name, status="MediaVerified", reason="",
                                   evidence=dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())))
        events.append(dict(seq=47, time="2026-01-01T00:00:00Z", kind="session.end", subject="xbox",
                           status="PlatformUnavailable", reason="services_absent", evidence={"verified": 46}))
        self.log.write_text("\n".join(map(json.dumps, events)), encoding="utf-8")
        self.events = monitor.read_records(self.log)

    def inspect(self):
        return system_vbi.inspect(self.archive, self.events, provider=self.provider)

    def test_cli_no_provider_even_with_matching_standalone_file(self):
        (self.folder / "system.vbi").write_bytes(self.data)
        before = {path: path.read_bytes() for path in self.folder.iterdir()}
        output = io.StringIO()
        args = ["monitor.py", str(self.log), "--system-vbi", "--archive", str(self.archive)]
        with (patch.object(sys, "argv", args), redirect_stdout(output), self.assertRaises(SystemExit) as error,
              patch.object(monitor.tk, "Tk", side_effect=AssertionError("GUI opened")),
              patch.object(monitor.vbi, "inspect_stream", side_effect=AssertionError("Unauthorized read"))):
            monitor.main()
        self.assertEqual(error.exception.code, 10)
        result = json.loads(output.getvalue())
        self.assertEqual(result["status"], "ProviderUnavailable")
        self.assertEqual(result["matched_packages"], 46)
        self.assertFalse(result["execution_authorized"])
        self.assertNotIn("vbi", result)
        self.assertEqual(result["sha256"], self.events[2]["evidence"]["sha256"])
        self.assertEqual({path: path.read_bytes() for path in self.folder.iterdir()}, before)

    def test_cli_rejects_unrelated_options(self):
        for option in (["--vbi", "system.vbi"], ["--once"], ["--boot-media"], ["--public-key", "key"]):
            with (self.subTest(option=option), patch.object(sys, "argv", ["monitor.py", "--system-vbi", *option]),
                  redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error):
                monitor.main()
            self.assertEqual(error.exception.code, 2)

    def test_host_cli_inspects_once_and_does_not_retain_provider(self):
        args = [str(self.log), "--archive", str(self.archive), "--system-vbi"]
        stream = ShortReads(self.data)
        self.provider.open_system_user_data.return_value = stream
        output = io.StringIO()
        with (redirect_stdout(output), patch.object(monitor.tk, "Tk", side_effect=AssertionError("GUI opened")),
              patch.object(sys, "argv", ["unrelated-host", "--other-option"])):
            monitor.main(args, system_provider=self.provider)
            self.assertEqual(sys.argv, ["unrelated-host", "--other-option"])
        report = json.loads(output.getvalue())
        self.assertEqual(report["status"], "StructureInspected")
        self.assertFalse(report["execution_authorized"])
        self.assertEqual(report["vbi"]["sha256"], hashlib.sha256(self.data).hexdigest())
        self.assertTrue(stream.closed)
        output = io.StringIO()
        with redirect_stdout(output), self.assertRaises(SystemExit) as error:
            monitor.main(args)
        self.assertEqual(error.exception.code, 10)
        self.assertEqual(json.loads(output.getvalue())["status"], "ProviderUnavailable")
        self.provider.open_system_user_data.assert_called_once_with(
            system_vbi.SystemPackage(self.events[2]["evidence"]["sha256"], 20480, 4096))

    def test_host_cli_denial_failure_and_mismatch_stay_closed(self):
        args = [str(self.log), "--archive", str(self.archive), "--system-vbi"]
        self.provider.open_system_user_data.side_effect = [
            PermissionError("private"), OSError("private"), ShortReads(self.data[:-1] + b"x")]
        for status, code in [("AccessDenied", 10), ("ReadFailed", 2), ("SourceMismatch", 2)]:
            output = io.StringIO()
            with self.subTest(status=status), redirect_stdout(output):
                with self.assertRaises(SystemExit) as error:
                    monitor.main(args, system_provider=self.provider)
                self.assertEqual(error.exception.code, code)
                result = json.loads(output.getvalue())
                self.assertEqual(result["status"], status)
                self.assertNotIn("vbi", result)
                self.assertNotIn("private", output.getvalue())
                self.assertFalse(result["execution_authorized"])

    def test_host_read_requires_explicit_action_and_matching_media(self):
        args = [str(self.log), "--archive", str(self.archive)]
        with redirect_stdout(io.StringIO()):
            monitor.main([*args, "--boot-media"], system_provider=self.provider)
        self.events[2]["evidence"]["sha256"] = "0" * 64
        self.log.write_text("\n".join(map(json.dumps, self.events)), encoding="utf-8")
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            monitor.main([*args, "--system-vbi"], system_provider=self.provider)
        self.assertEqual(error.exception.code, 2)
        self.provider.open_system_user_data.assert_not_called()

    def test_host_viewer_requests_only_on_click_and_clears_stale_result(self):
        root = monitor.tk.Tk()
        self.addCleanup(root.destroy)
        root.withdraw()
        original = self.log.read_bytes()
        stream = ShortReads(self.data)
        self.provider.open_system_user_data.side_effect = [stream, PermissionError("private")]
        with (patch.object(monitor.tk, "Tk", return_value=root), patch.object(root, "mainloop"),
              patch.object(monitor, "SYNTHETIC", self.folder / "unused.jsonl")):
            monitor.main([str(self.log), "--archive", str(self.archive)], system_provider=self.provider)

        def button(parent, name):
            return next(w for w in parent.winfo_children()
                        if isinstance(w, monitor.ttk.Button) and w.cget("text") == name)

        button(root.winfo_children()[0], "Platform…").invoke()
        dialog = next(w for w in root.winfo_children() if isinstance(w, monitor.tk.Toplevel))
        self.provider.open_system_user_data.assert_not_called()
        access = button(dialog, "Check SystemOS access")
        for expected in ("StructureInspected", "AccessDenied"):
            access.invoke()
            deadline = time.monotonic() + 5
            while access.instate(["disabled"]):
                self.assertLess(time.monotonic(), deadline)
                root.update()
                time.sleep(0.01)
            labels = "\n".join(w.cget("text") for w in dialog.winfo_children() if isinstance(w, monitor.tk.Label))
            self.assertIn(expected, labels)
            self.assertIn("Matched 46 recovery packages", labels)
            self.assertIn("execution remains unauthorized", labels)
            self.assertNotIn("private", labels)
            self.assertEqual(hashlib.sha256(self.data).hexdigest() in labels, expected == "StructureInspected")
        self.assertEqual(self.provider.open_system_user_data.call_count, 2)
        self.assertTrue(stream.closed)
        self.assertEqual(self.log.read_bytes(), original)

    def test_no_provider_call_before_complete_matching_inventory(self):
        rows = self.events
        for invalid in (rows[:-1], rows[1:], rows + rows[-1:], [*rows[:-1], dict(rows[-1], status="Failed")],
                        [dict(rows[0], subject="SYSTEM.XVD"), *rows[1:]],
                        [dict(rows[0], status="IntegrityFailed"), *rows[1:]],
                        [dict(rows[0], evidence=dict(bytes=20480, sha256="0" * 64)), *rows[1:]]):
            with self.assertRaises(ValueError):
                system_vbi.inspect(self.archive, invalid, provider=self.provider)
        for size, field in [(0, None), (4096, bytes(32))]:
            self.make_media(size, field)
            with self.assertRaises(ValueError):
                self.inspect()
        self.provider.open_system_user_data.assert_not_called()

    def test_any_archive_difference_blocks_system_read(self):
        with zipfile.ZipFile(self.archive) as source:
            original = {name: source.read(name) for name in source.namelist()}
        key = "$SystemUpdate/other-41.xvd"
        data = original[key]
        for case, replacement in (
                ("changed", {key: data[:-1] + b"x"}),
                ("truncated", {key: data[:-4096]}),
                ("missing", {}),
                ("renamed", {"$SystemUpdate/renamed.xvd": data}),
                ("duplicate", {key: data, "$SystemUpdate/OTHER-41.XVD": data}),
                ("misplaced", {"other/other-41.xvd": data}),
                ("extra", {key: data, "$SystemUpdate/extra.xvd": data})):
            with self.subTest(case=case):
                with zipfile.ZipFile(self.archive, "w") as archive:
                    for name, payload in original.items():
                        if name != key:
                            archive.writestr(name, payload)
                    for name, payload in replacement.items():
                        archive.writestr(name, payload)
                with self.assertRaises(ValueError):
                    self.inspect()
                self.provider.open_system_user_data.assert_not_called()

    def test_full_archive_with_directory_and_out_of_order_records(self):
        with zipfile.ZipFile(self.archive, "a") as archive:
            archive.writestr("$SystemUpdate/", b"")
        self.events[:-1] = reversed(self.events[:-1])
        for index, row in enumerate(self.events, 1):
            row["seq"] = index
        self.provider.open_system_user_data.return_value = ShortReads(self.data)
        result = self.inspect()
        self.assertEqual(result["status"], "StructureInspected")
        self.assertEqual(result["matched_packages"], 46)
        self.assertFalse(result["execution_authorized"])
        self.provider.open_system_user_data.assert_called_once()

    def test_denied_and_failed_reads_do_not_leak_provider_diagnostics(self):
        for error, status in [(PermissionError, "AccessDenied"), (OSError, "ReadFailed")]:
            self.provider.open_system_user_data.side_effect = error("private details")
            result = self.inspect()
            self.assertEqual(result["status"], status)
            self.assertFalse(result["execution_authorized"])
            self.assertNotIn("private details", json.dumps(result))
            self.assertNotIn("vbi", result)

    def test_truncated_trailing_malformed_and_mismatched_streams_are_closed(self):
        for data, status in [(b"", "ReadFailed"), (self.data[:-1], "ReadFailed"),
                             (self.data + b"x", "ReadFailed"), (bytes(4096), "ReadFailed"),
                             (self.data[:-1] + b"x", "SourceMismatch")]:
            with self.subTest(length=len(data), status=status):
                stream = ShortReads(data)
                self.provider.open_system_user_data.return_value = stream
                result = self.inspect()
                self.assertTrue(stream.closed)
                self.assertEqual(result["status"], status)
                self.assertNotIn("vbi", result)
                self.assertFalse(result["execution_authorized"])

    def test_stream_bound_to_container_identity_with_no_execution_or_export(self):
        stream = ShortReads(self.data)
        self.provider.open_system_user_data.return_value = stream
        original = self.log.read_bytes()
        result = self.inspect()
        request = system_vbi.SystemPackage(self.events[2]["evidence"]["sha256"], 20480, 4096)
        self.provider.open_system_user_data.assert_called_once_with(request)
        self.assertTrue(stream.closed)
        self.assertEqual(result["status"], "StructureInspected")
        self.assertFalse(result["execution_authorized"])
        self.assertEqual(result["vbi"]["sha256"], hashlib.sha256(self.data).hexdigest())
        self.assertIn("unverified", result["vbi"]["scope"])
        self.assertNotIn("testdata", json.dumps(result))
        self.assertEqual(self.log.read_bytes(), original)
        self.assertEqual(set(self.folder.iterdir()), {self.archive, self.log})

    def test_platform_access_rechecks_the_session(self):
        root = monitor.tk.Tk()
        self.addCleanup(root.destroy)
        root.withdraw()
        dialog = monitor.show_platform(root, self.log, self.archive)
        button = next(w for w in dialog.winfo_children() if isinstance(w, monitor.ttk.Button)
                      and w.cget("text") == "Check SystemOS access")
        for expected in ("ProviderUnavailable", "Boot media check failed"):
            button.invoke()
            deadline = time.monotonic() + 5
            while button.instate(["disabled"]):
                self.assertLess(time.monotonic(), deadline)
                root.update()
                time.sleep(0.01)
            labels = [w.cget("text") for w in dialog.winfo_children() if isinstance(w, monitor.tk.Label)]
            self.assertIn(expected, "\n".join(labels))
            self.log.write_text("{}\n", encoding="utf-8")

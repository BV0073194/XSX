import io
import json
import sys
import tempfile
import time
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import Mock, patch

from m28 import monitor
from m28.monitor import validate


class ValidateTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "events.jsonl"
        self.event = dict(seq=1, time=0, kind="media.mount", subject="disk",
                          status="ok", reason="", evidence={})

    def test_missing_field(self):
        del self.event["status"]
        self.path.write_text(json.dumps(self.event), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Line 1: missing fields .*status"):
            validate(self.path)

    def test_sequence_gap(self):
        lines = [json.dumps(self.event), json.dumps(dict(self.event, seq=3))]
        self.path.write_text("\n".join(lines), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Line 2: non-contiguous seq 3"):
            validate(self.path)


class ViewerTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.real = Path(tmp.name) / "events.jsonl"
        self.controls = Path(tmp.name) / "synthetic.jsonl"
        self.write_logs("Alpha")

        # Build the actual widgets without showing a window or blocking the suite.
        window = monitor.tk.Tk()
        self.addCleanup(window.destroy)
        window.withdraw()
        synthetic = patch.object(monitor, "SYNTHETIC", self.controls)
        synthetic.start()
        self.addCleanup(synthetic.stop)
        with (patch.object(sys, "argv", ["monitor.py", str(self.real)]),
              patch.object(monitor.tk, "Tk", return_value=window),
              patch.object(window, "mainloop")):
            monitor.main()

        self.window = window
        toolbar, notebook, self.footer = window.winfo_children()
        self.entry = next(w for w in toolbar.winfo_children() if isinstance(w, monitor.ttk.Entry))
        self.buttons = {w.cget("text"): w for w in toolbar.winfo_children() if isinstance(w, monitor.ttk.Button)}
        self.refresh = self.buttons["Refresh"]
        self.trees = [tab.winfo_children()[0] for tab in notebook.winfo_children()]

    def write_logs(self, name):
        event = dict(seq=1, time="2026-01-01T00:00:00Z", reason="", evidence={})
        media = dict(event, kind="media.integrity", subject=name + ".xvd", status="IntegrityFailed")
        other = dict(event, seq=2, kind="media.cik", subject="Beta.xvd",
                     status="CikUnavailable", reason="no_odk")
        control = dict(event, kind="control.test", subject=name + " control", status="Failed")
        passed = dict(control, seq=2, subject="Beta control", status="Passed")
        for path, records in ((self.real, [media, other]), (self.controls, [control, passed])):
            path.write_text("\n".join(map(json.dumps, records)), encoding="utf-8")

    def filter_by(self, text):
        self.entry.delete(0, "end")
        self.entry.insert(0, text)

    def assert_subjects(self, real, controls):
        visible = [[tree.set(item, "Subject") for item in tree.get_children()]
                   for tree in self.trees]
        self.assertEqual(visible, [real, controls])

    def test_subject_filter_and_clear(self):
        self.filter_by("  lPH  ")
        self.assert_subjects(["Alpha.xvd"], ["Alpha control"])
        self.filter_by("")
        self.assert_subjects(["Alpha.xvd", "Beta.xvd"], ["Alpha control", "Beta control"])

    def test_status_filter_excludes_reasons(self):
        self.filter_by("fAiLeD")
        self.assert_subjects(["Alpha.xvd"], ["Alpha control"])
        self.filter_by("unavailable")
        self.assert_subjects(["Beta.xvd"], [])
        self.filter_by("no_odk")
        self.assert_subjects([], [])

    def test_platform_preview_only_shows_a_matching_research_frame(self):
        capture = monitor.platform_report.FrameCapture()
        capture.put((1, bytes([23, 41, 59]) * (1280 * 720)))
        capture.save(self.real.parent, monitor.read_records(self.real))
        self.buttons["Platform…"].invoke()
        dialog = next(w for w in self.window.winfo_children() if isinstance(w, monitor.tk.Toplevel))
        image = next(w.image for w in dialog.winfo_children() if hasattr(w, "image"))
        self.assertEqual((image.width(), image.height()), (640, 360))
        self.assertEqual(image.get(0, 0), (23, 41, 59))
        dialog.destroy()
        self.write_logs("Other")
        self.buttons["Platform…"].invoke()
        dialog = next(w for w in self.window.winfo_children() if isinstance(w, monitor.tk.Toplevel))
        self.assertFalse(any(hasattr(w, "image") for w in dialog.winfo_children()))

    def test_refresh_reloads_both_tabs_and_preserves_filter(self):
        self.filter_by("FaIl")
        self.assert_subjects(["Alpha.xvd"], ["Alpha control"])
        self.write_logs("Gamma")
        self.refresh.invoke()
        self.assertEqual(self.entry.get(), "FaIl")
        self.assert_subjects(["Gamma.xvd"], ["Gamma control"])
        self.filter_by("")
        self.assert_subjects(["Gamma.xvd", "Beta.xvd"], ["Gamma control", "Beta control"])

    def test_boot_dashboard_launches_the_research_guest_once(self):
        process = Mock()
        process.poll.return_value = None
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            binary = root / "build" / "Release" / "xsx.exe"
            binary.parent.mkdir(parents=True)
            binary.write_bytes(b"fixture")
            with patch.object(monitor, "ROOT", root), \
                 patch.object(monitor.subprocess, "Popen", return_value=process) as popen, \
                 patch.object(self.window, "after", return_value="after#1"):
                self.buttons["Boot dashboard"].invoke()
                self.buttons["Boot dashboard"].invoke()

        popen.assert_called_once()
        command = popen.call_args.args[0]
        self.assertEqual(command, [str(binary), "dashboard"])
        self.assertEqual(popen.call_args.kwargs["cwd"], root)

    def test_boot_dashboard_reports_a_missing_release_build(self):
        with tempfile.TemporaryDirectory() as directory, \
             patch.object(monitor, "ROOT", Path(directory)), \
             patch.object(monitor.messagebox, "showerror") as showerror:
            self.buttons["Boot dashboard"].invoke()

        showerror.assert_called_once()
        self.assertIn("Build the Release xsx target", showerror.call_args.args[1])

    def test_open_osu_archive_routes_selected_zip_to_read_only_inspector(self):
        selected = self.real.parent / "OSU1.zip"
        with patch.object(monitor.filedialog, "askopenfilename", return_value=str(selected)) as choose, \
             patch.object(monitor, "show_platform") as inspect:
            self.buttons["Open OSU ZIP…"].invoke()

        choose.assert_called_once()
        self.assertIn(("Xbox OSU recovery ZIP", "*.zip"), choose.call_args.kwargs["filetypes"])
        inspect.assert_called_once_with(
            self.window, self.real, selected, system_provider=None
        )

    def wait_for_audit(self):
        deadline = time.monotonic() + 5
        while self.refresh.instate(["disabled"]):
            self.assertLess(time.monotonic(), deadline, "Signature audit did not complete")
            self.window.update()
            time.sleep(0.01)

    def test_key_comparison_refresh_and_clear(self):
        events = []
        for name, digest in (("Alpha.XVD", "A" * 64), ("Beta.xvd", "b" * 64)):
            events.append(dict(seq=len(events)+1, time="2026-01-01T00:00:00Z", subject=name,
                               kind="media.integrity", status="MediaVerified", reason="",
                               evidence={"sha256": digest}))
            events.append(dict(events[-1], seq=len(events)+1, kind="media.signature",
                               status="SignatureUnchecked", reason="no_publisher_key", evidence={}))
        self.real.write_text("\n".join(map(json.dumps, events)), encoding="utf-8")
        self.controls.write_bytes(self.real.read_bytes())
        original = self.real.read_bytes()
        report = dict(headers={"alpha.xvd": "Match", "beta.xvd": "Mismatch"},
                      sha256={"alpha.xvd": "a" * 64, "beta.xvd": "b" * 64}, cng_sha256="c" * 64)
        key = self.real.with_name("public.pem")

        def signatures(tab):
            return [tab.set(item, "Signature") for item in tab.get_children()]

        real, controls = self.trees
        with (patch.object(monitor.filedialog, "askopenfilename", return_value=str(key)),
              patch.object(monitor, "signature_report", side_effect=[report, ValueError("bad key")]) as audit):
            self.buttons["Public key…"].invoke()
            self.wait_for_audit()
            audit.assert_called_once_with(monitor.ROOT / "OSU1_ZipDrop/OSU1.zip", key)
            self.assertEqual(signatures(real), ["Match", "Mismatch"])
            self.assertEqual(signatures(controls), ["SignatureUnchecked"] * 2)
            self.filter_by("mismatch")
            self.assert_subjects(["Beta.xvd"], [])
            self.refresh.invoke()
            self.wait_for_audit()
            self.assertIn("bad key", self.footer.cget("text"))
            self.assertEqual(self.entry.get(), "mismatch")
            self.assert_subjects([], [])
            self.filter_by("")
            self.assertEqual(signatures(real), ["SignatureUnchecked"] * 2)
            self.buttons["Clear key"].invoke()
            self.assertEqual(audit.call_count, 2)
        self.assertEqual(self.real.read_bytes(), original)
        self.assertEqual(self.controls.read_bytes(), original)

    def test_signature_results_require_the_same_file(self):
        rows = {name: {} for name in ("other.xvd", "unknown.xvd", "old.xvd", "empty.xvd")}
        report = dict(headers={"unknown.xvd": "Match", "old.xvd": "Match", "empty.xvd": "MissingSignature"},
                      sha256={name: "a" * 64 for name in rows})
        monitor.apply_signatures(rows, {"old.xvd": "b" * 64, "empty.xvd": "a" * 64}, report)
        self.assertEqual([row["Signature"] for row in rows.values()],
                         ["NotInArchive", "NoDigest", "SourceMismatch", "MissingSignature"])


class MonitorTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.real = dict(seq=1, time="2026-01-01T00:00:00Z", kind="media.cik",
                         subject="disk", status="CikUnavailable", reason="no_odk", evidence={})
        self.control = dict(self.real, kind="control.test", subject="fixture",
                            status="Passed", reason="")

    def test_record_sources(self):
        validate(self.real)
        validate(self.control, True)
        with self.assertRaises(ValueError):
            validate(self.control)
        with self.assertRaises(ValueError):
            validate(self.real, True)

    def test_invalid_records(self):
        missing = self.real.copy()
        del missing["subject"]
        with self.assertRaises(ValueError):
            validate(missing)
        for change in (dict(extra=True), dict(seq=True), dict(seq=0), dict(evidence=[]),
                       dict(time="2026-01-01T01:00:00+01:00"), dict(subject=42),
                       dict(kind="unknown"), dict(status="MediaVerified"), dict(reason="unknown")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                validate(dict(self.real, **change))

    def test_input_reason(self):
        sample = self.root / "sample"
        self.assertEqual(monitor.input_reason(None), "no_odk")
        self.assertEqual(monitor.input_reason(sample), "missing_file")
        self.assertEqual(monitor.input_reason(self.root), "missing_file")
        for size in (0, 31, 33):
            sample.write_bytes(bytes(size))
            self.assertEqual(monitor.input_reason(sample), "invalid_length")
        sample.write_bytes(bytes(32))
        self.assertEqual(monitor.input_reason(sample), "provider_unavailable")

    def test_synthetic_rows(self):
        path = self.root / "synthetic.jsonl"
        second = dict(self.control, seq=2, subject="other", status="Failed")
        with patch.object(monitor, "SYNTHETIC", path):
            path.write_text(json.dumps(self.control) + "\n" + json.dumps(second), encoding="utf-8-sig")
            self.assertEqual(monitor.synthetic_rows(), [self.control, second])
            for rows in ([], [self.real], [self.control, dict(second, seq=3)],
                         [self.control, dict(self.control, seq=2)]):
                with self.subTest(rows=rows), self.assertRaises(ValueError):
                    path.write_text("\n".join(map(json.dumps, rows)), encoding="utf-8")
                    monitor.synthetic_rows()

    def invoke_once(self, runner, output):
        with (patch.object(monitor, "ROOT", self.root),
              patch.object(sys, "argv", ["monitor.py", "--once"]),
              patch.object(sys, "path", sys.path.copy()),
              patch("m27.monitor.run", side_effect=runner) as run,
              patch.object(monitor.tk, "Tk", side_effect=AssertionError("GUI opened")),
              redirect_stdout(output)):
            monitor.main()
            run.assert_called_once()
            self.assertIs(run.call_args.args[-1], True)

    def test_once_headless_publishes_native_bytes(self):
        end = dict(self.real, seq=2, kind="session.end", subject="xbox",
                   status="PlatformUnavailable", reason="unavailable")
        data = (json.dumps(self.real) + "\r\n" + json.dumps(end) + "\r\n").encode()

        def capture(native, *args):
            (native / "events.jsonl").write_bytes(data)
            return 0

        output = io.StringIO()
        self.invoke_once(capture, output)
        folder = Path(output.getvalue().strip())
        self.assertEqual(folder.parent, self.root / "out" / "m28")
        self.assertEqual((folder / "native/events.jsonl").read_bytes(), data)
        self.assertEqual((folder / "events.jsonl").read_bytes(), data)
        self.assertEqual(validate(folder / "events.jsonl"), 2)

    def test_once_rejects_incomplete_inventory(self):
        def incomplete(native, *args):
            (native / "events.jsonl").write_text(json.dumps(self.real), encoding="utf-8")
            return 0

        output = io.StringIO()
        with self.assertRaisesRegex(ValueError, "Incomplete native inventory"):
            self.invoke_once(incomplete, output)
        self.assertEqual(output.getvalue(), "")
        self.assertFalse(list(self.root.glob("out/m28/*/events.jsonl")))

    def test_once_propagates_native_failure(self):
        output = io.StringIO()
        with self.assertRaises(SystemExit) as failure:
            self.invoke_once(lambda *args: 7, output)
        self.assertEqual(failure.exception.code, 7)
        self.assertEqual(output.getvalue(), "")

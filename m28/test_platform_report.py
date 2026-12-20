import hashlib
import json
import subprocess
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

from m28 import monitor
from m28.platform_report import FrameCapture, describe_services, read_frame, read_summary


def event(kind, subject, status, reason="", **evidence):
    return dict(kind=kind, subject=subject, status=status, reason=reason, evidence=evidence)


class PlatformReportTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.path = self.folder / "events.jsonl"
        self.frame = self.folder / "research.ppm"
        self.report = self.folder / "platform.json"
        self.capture = FrameCapture()
        self.pixels = bytes(1280 * 720 * 3)
        self.events = [
            event("entry.taken", "stage1", "EntryTaken", vps=list(range(8))),
            event("entry.taken", "stage2", "EntryTaken", vps=[0, 0, 2, True, 8, -1, "4"]),
            event("entry.taken", "xbox", "EntryTaken", vps=[0, 1]),
            event("platform.state", "publisher", "PUBLISHER_UNTRUSTED", "trust_anchor_absent"),
            event("platform.state", "platform", "PLATFORM_UNAVAILABLE", "services_absent"),
            event("media.integrity", "a.xvd", "MediaVerified"),
            event("media.integrity", "b.xvd", "IntegrityFailed"),
            event("media.signature", "a.xvd", "SignatureUnchecked"),
            event("media.cik", "a.xvd", "CikUnavailable", "no_odk"),
            event("session.end", "xbox", "PlatformUnavailable", "services_absent"),
        ]

    def publish(self):
        self.path.write_text("\n".join(map(json.dumps, self.events)), encoding="utf-8-sig")

    def test_live_service_report_requires_eight_ordered_samples_and_resume(self):
        valid = dict(kind="whp.hv1.v1", vp_ticks=list(range(1, 9)), paused=9, resumed=10)
        summary = describe_services(b"guest started\n" + json.dumps(valid).encode() + b"\r\n")
        self.assertIn("Processor IDs 0 through 7 verified", summary)
        self.assertIn("Xbox SystemOS was not started", summary)
        for change in (dict(vp_ticks=list(range(1, 8))), dict(vp_ticks=[1, 2, 3, 4, 5, 5, 7, 8]),
                       dict(vp_ticks=[True, 2, 3, 4, 5, 6, 7, 8]), dict(paused=7),
                       dict(resumed=9), dict(resumed=1 << 64), dict(kind="unknown"),
                       dict(execution_authorized=True)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                describe_services(json.dumps({**valid, **change}))
        for bad in (b"", b"bad json", b"[]", b"{}"):
            with self.assertRaises(ValueError):
                describe_services(bad)

    def test_service_failure_ignores_partial_output_and_never_searches_path(self):
        with patch.object(monitor, "ROOT", self.folder), patch.object(monitor.subprocess, "run") as run:
            with self.assertRaises(FileNotFoundError):
                monitor.check_vm_services()
            run.assert_not_called()
            binary = self.folder / "build" / "Release" / "xsx.exe"
            binary.parent.mkdir(parents=True)
            binary.touch()
            run.return_value = subprocess.CompletedProcess([], 1, stdout=b"partial result")
            with self.assertRaisesRegex(RuntimeError, "exited with code 1"):
                monitor.check_vm_services()
            self.assertEqual(run.call_args.args[0], [str(binary), "platform-services"])
            self.assertGreater(run.call_args.kwargs["timeout"], 0)

    def test_live_check_does_not_change_xbox_status_or_reuse_stale_success(self):
        self.events.insert(2, event("chain.state", "research", "Committed"))
        self.capture.save(self.folder, self.events)
        self.publish()
        before = {p: p.read_bytes() for p in self.folder.iterdir()}
        root = monitor.tk.Tk()
        self.addCleanup(root.destroy)
        root.withdraw()
        provider = Mock()
        with patch.object(monitor, "check_vm_services", side_effect=["Live guest OK", RuntimeError("offline")]) as run:
            dialog = monitor.show_platform(root, self.path, self.folder / "unused.zip", system_provider=provider)
            dialog.withdraw()
            buttons = {w.cget("text"): w for w in dialog.winfo_children() if isinstance(w, monitor.ttk.Button)}
            run.assert_not_called()
            for expected in ("Live guest OK", "VM service check failed. offline"):
                button = buttons["Check VM services"]
                button.invoke()
                self.assertTrue(buttons["Check SystemOS access"].instate(["disabled"]))
                deadline = time.monotonic() + 5
                while button.instate(["disabled"]):
                    self.assertLess(time.monotonic(), deadline)
                    root.update()
                    time.sleep(0.01)
                labels = "\n".join(w.cget("text") for w in dialog.winfo_children() if isinstance(w, monitor.tk.Label))
                self.assertIn(expected, labels)
                self.assertIn("Xbox platform unavailable", labels)
                self.assertFalse(buttons["Check boot media"].instate(["disabled"]))
            self.assertNotIn("Live guest OK", labels)
            self.assertEqual(run.call_count, 2)
        provider.open_system_user_data.assert_not_called()
        self.assertEqual(before, {p: p.read_bytes() for p in self.folder.iterdir()})

    def test_latest_frame_and_observed_counts(self):
        self.events.insert(2, event("chain.state", "research", "Committed"))
        self.capture.put((1, self.pixels))
        self.capture.put((2, self.pixels))
        changed = bytearray(self.pixels)
        changed[-1] = 17
        self.capture.put((4, changed))
        changed[-1] = 0
        self.assertFalse(self.capture.full())
        report = self.capture.save(self.folder, self.events)
        self.publish()
        expected = b"P6\n1280 720\n255\n" + self.pixels[:-1] + bytes([17])
        self.assertEqual(read_frame(self.path), expected)
        self.assertEqual(report, json.loads(self.report.read_text(encoding="utf-8")))
        self.assertEqual(report["display"], dict(frames=3, last_round=4, changes=1,
                                                 sha256=hashlib.sha256(expected).hexdigest()))
        self.assertEqual(report["research"], dict(committed=True, entered_vps=dict(stage1=8, stage2=2, stage3=0)))
        self.assertEqual(report["media"], dict(verified=1, signature_unchecked=1, cik_unavailable=1))
        self.assertEqual(report["xbox"]["publisher"]["reason"], "trust_anchor_absent")
        self.assertEqual(report["xbox"]["platform"]["status"], "PLATFORM_UNAVAILABLE")
        self.assertEqual(report["xbox"]["session"]["reason"], "services_absent")
        self.assertIn("Last round 4", read_summary(self.path))

    def test_invalid_frames_do_not_advance_capture(self):
        self.capture.put((2, self.pixels))
        for number, pixels in [(0, self.pixels), (True, self.pixels), (1, self.pixels),
                               (2, self.pixels), (3, b"short"), (3, self.pixels + b"x")]:
            with self.subTest(number=number), self.assertRaises(ValueError):
                self.capture.put((number, pixels))
        self.assertEqual(self.capture.save(self.folder, self.events)["display"]["frames"], 1)

    def test_missing_files_legacy_log_and_empty_capture(self):
        self.assertIsNone(read_frame(self.path))
        self.assertIn("No readable", read_summary(self.path))
        self.publish()
        original = self.path.read_bytes()
        self.assertIn("Xbox platform unavailable (services absent)", read_summary(self.path))
        report = self.capture.save(self.folder, self.events)
        self.assertFalse(report["research"]["committed"])
        self.assertEqual(report["display"], dict(frames=0, last_round=None, changes=0, sha256=None))
        self.assertFalse(self.frame.exists())
        self.assertIsNone(read_frame(self.path))
        self.assertEqual(self.path.read_bytes(), original)

    def test_stale_or_invalid_display_is_ignored(self):
        self.capture.put((1, self.pixels))
        self.publish()
        self.capture.save(self.folder, self.events)
        image = self.frame.read_bytes()
        self.frame.write_bytes(image[:-1] + b"x")
        self.assertIsNone(read_frame(self.path))
        self.frame.write_bytes(image)
        self.events = [event("media.integrity", "old.xvd", "MediaVerified")]
        self.publish()
        self.assertIsNone(read_frame(self.path))
        self.assertIn("Xbox platform unreported", read_summary(self.path))
        self.report.write_text("{}", encoding="utf-8")
        self.assertIsNone(read_frame(self.path))
        self.assertIn("1 verified", read_summary(self.path))

    def test_bad_ppm_or_malformed_events_are_not_displayed(self):
        self.capture.put((1, self.pixels))
        self.publish()
        report = self.capture.save(self.folder, self.events)
        for image in (b"P5\n1280 720\n255\n" + self.pixels, b"P6\n1280 720\n255\n" + self.pixels[:-1]):
            self.frame.write_bytes(image)
            report["display"]["sha256"] = hashlib.sha256(image).hexdigest()
            self.report.write_text(json.dumps(report), encoding="utf-8")
            self.assertIsNone(read_frame(self.path))
        self.events = [event("platform.state", "platform", 42)]
        self.publish()
        self.assertIn("No readable", read_summary(self.path))

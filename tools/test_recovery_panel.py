"""Recovery tab regressions using local journals and a hidden Tk window."""
import json
from pathlib import Path
import sys
import tempfile
import tkinter as tk
import unittest
from unittest.mock import Mock, patch

from tools import recovery_panel as recovery


def event(kind, subject, status, reason="", **evidence):
    return dict(kind=kind, subject=subject, status=status, reason=reason,
                time="2025-01-01T00:00:00Z", evidence=evidence)


def inventory():
    home = recovery.check_home
    rows = [event("stage.state", name, "MediaVerified") for name in home.STAGES]
    for name, rip in zip(home.STAGES, home.RIPS, strict=True):
        rows.append(event("stage.state", name, "HandoffAuthorized"))
        rows.append(event("entry.taken", name, "EntryTaken", rip=hex(rip), vps=list(range(8))))
    rows.extend([
        event("chain.state", "research", "Committed"),
        event("platform.state", "publisher", "PUBLISHER_UNTRUSTED", "trust_anchor_absent"),
        event("platform.state", "platform", "PLATFORM_UNAVAILABLE", "services_absent"),
    ])
    packages = list(home.boot_inventory.PACKAGES)
    packages.extend(f"test-{i}.xvd" for i in range(46 - len(packages)))
    for name in packages:
        rows.extend([
            event("media.integrity", name, "MediaVerified", pages=1, bytes=4096, sha256="a" * 64),
            event("media.signature", name, "SignatureUnchecked", "no_publisher_key", severity="warning"),
            event("media.cik", name, "CikUnavailable", "no_odk"),
        ])
    return rows + [event("session.end", "xbox", "PlatformUnavailable", "services_absent", verified=46)]


class RecoveryPanelTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "events.jsonl"
        self.launch = self.enterContext(patch.object(recovery.subprocess, "Popen"))
        self.latest = self.enterContext(patch.object(recovery.monitor, "find_latest_events", return_value=self.path))
        self.capture = self.enterContext(patch.object(recovery.monitor, "run_once"))
        self.home = Mock()
        self.root = tk.Tk()
        self.root.withdraw()
        self.addCleanup(self.root.destroy)
        self.panel = recovery.RecoveryPanel(self.root, open_home=self.home)
        self.addCleanup(self.panel.close)

    def save(self, rows):
        self.path.write_text("".join(json.dumps({"seq": i, **row}) + "\n"
                                     for i, row in enumerate(rows, 1)), encoding="utf-8")

    def visible(self):
        tree = self.panel.tree
        return [tree.item(item, "values") for item in tree.get_children()]

    def test_refresh_filters_saved_subject_or_status_only_without_execution(self):
        rows = inventory()
        self.save(rows)
        original = self.path.read_bytes()
        self.latest.assert_not_called()
        self.assertTrue(self.panel.refresh())
        self.assertEqual(len(self.visible()), len(rows))
        self.panel.query.set(" SyStEm.XvD ")
        self.assertEqual([r[1] for r in self.visible()], ["MediaVerified", "SignatureUnchecked", "CikUnavailable"])
        self.panel.query.set("no_odk")
        self.assertFalse(self.visible())
        self.panel.query.set("signatureunchecked")
        self.assertEqual(len(self.visible()), 46)
        self.assertEqual(self.path.read_bytes(), original)
        self.save([event("session.end", "xbox", "Stopped")])
        self.panel.refresh_button.invoke()
        self.assertFalse(self.visible())
        self.assertEqual(self.panel.query.get(), "signatureunchecked")
        self.panel.query.set("")
        self.assertEqual(self.visible()[0][1], "Stopped")
        self.launch.assert_not_called()
        self.capture.assert_not_called()
        self.home.assert_not_called()

    def test_missing_or_invalid_sessions_clear_stale_rows_and_disable_viewer(self):
        self.assertFalse(self.panel.refresh())
        self.assertIn("No saved session", self.panel.status["text"])
        end = event("session.end", "xbox", "Stopped")
        rows = inventory()
        for invalid in ([{}], [dict(end, seq=2)], [dict(end, status="Ready")], rows[:-1],
                        rows[1:], rows + [end], [event("control.test", "demo", "Passed"), end]):
            with self.subTest(first=invalid[0]):
                self.save([end])
                self.assertTrue(self.panel.refresh())
                self.save(invalid)
                self.assertFalse(self.panel.refresh())
                self.assertFalse(self.visible())
                self.assertIsNone(self.panel.path)
                self.assertTrue(self.panel.viewer_button.instate(["disabled"]))
        self.launch.assert_not_called()

    def test_home_and_standalone_viewer_require_separate_explicit_actions(self):
        self.save([event("session.end", "xbox", "Failed")])
        self.assertTrue(self.panel.load_session(str(self.path)))
        self.panel.home_button.invoke()
        self.home.assert_called_once_with()
        self.launch.assert_not_called()
        self.panel.viewer_button.invoke()
        root = recovery.monitor.ROOT
        self.launch.assert_called_once_with([sys.executable, "-B", str(root / "m28" / "monitor.py"),
                                             str(self.path)], cwd=root)
        self.latest.assert_not_called()
        self.save([])
        self.panel.viewer_button.invoke()
        self.assertEqual(self.launch.call_count, 1)
        self.assertFalse(self.visible())
        self.capture.assert_not_called()

    def test_controls_and_table_fit_compact_and_expanded_views(self):
        for width, height in ((600, 249), (1600, 900)):
            with self.subTest(width=width):
                self.panel.place(x=0, y=0, width=width, height=height)
                self.root.update_idletasks()
                self.assertGreater(self.panel.tree.winfo_width(), width - 100)
                self.assertGreater(self.panel.tree.winfo_height(), height - 180)
                self.assertLessEqual(self.panel.status.winfo_y() + self.panel.status.winfo_height(), height)
                for button in (self.panel.home_button, self.panel.viewer_button, self.panel.refresh_button):
                    self.assertGreater(button.winfo_width(), 1)
                    self.assertLessEqual(button.winfo_x() + button.winfo_width(), width)

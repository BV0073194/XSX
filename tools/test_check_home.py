"""Synthetic native journal tests for the read-only Home handoff diagnostic."""
import io
import json
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import Mock, patch

from m27.monitor import Journal, RIPS, STAGES
from tools import check_home


class HomeCheckTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "events.jsonl"
        self.archive = Path(folder.name) / "absent.zip"
        self.rows = []
        journal = Journal(io.StringIO(), self.rows.append)
        for stage in STAGES:
            journal.accept(f"M27 {stage} MediaVerified 0")
        for stage, rip, tag in zip(STAGES, RIPS, ("ENTRY", "ENTER2", "ENTER3"), strict=True):
            journal.accept(f"M27 {stage} HandoffAuthorized {rip:x}")
            for vp in range(8):
                journal.accept(f"{tag} {vp} {rip:x}")
            journal.accept(f"M27 {stage} EntryTaken {rip:x}")
        journal.accept("COMMITTED")
        journal.accept("STATE XBOX publisher PUBLISHER_UNTRUSTED trust_anchor_absent")
        journal.accept("STATE XBOX platform PLATFORM_UNAVAILABLE services_absent")
        names = ["host.xvd", "ScarlettHost.xvd", "system.xvd", "updater.xvd"]
        for name in names + [f"item-{i}.xvd" for i in range(42)]:
            journal.accept(f"ITEM {name} 20480 1 0 {'a' * 64}")
            if name in names[1:]:
                journal.accept(f"XVD {name} 1 {'a' * 64} 1")
        journal.accept("DECISION")
        journal.finish((46, 46, 0, 0, True))
        self.save(self.rows)

    def save(self, rows):
        self.path.write_text("".join(json.dumps(dict(row, seq=i)) + "\n"
                                     for i, row in enumerate(rows, 1)), encoding="utf-8")

    def test_cli_blocked_on_complete_session(self):
        before = self.path.read_bytes()
        output = io.StringIO()
        with patch.object(check_home.system_vbi, "inspect", return_value={"status": "ProviderUnavailable"}), \
                redirect_stdout(output):
            self.assertEqual(check_home.main([str(self.path)]), 10)
        result = json.loads(output.getvalue())
        self.assertEqual(result["platform_decisions"]["publisher"]["reason"], "trust_anchor_absent")
        self.assertEqual(result["platform_decisions"]["platform"]["reason"], "services_absent")
        self.assertFalse(result["home_started"])
        self.assertEqual(before, self.path.read_bytes())

    def test_read_only_result_cannot_grant_execution(self):
        provider = Mock()
        with patch.object(check_home.system_vbi, "inspect", return_value={"status": "StructureInspected"}) as read:
            result = check_home.assess(self.path, self.archive, provider=provider)
        read.assert_called_once_with(self.archive, self.rows, provider=provider)
        self.assertFalse(result["execution_authorized"])
        self.assertFalse(result["home_started"])

    def test_incomplete_or_contradictory_evidence_rejected_before_access(self):
        rows = self.rows
        invalid = [
            rows[1:], rows[:-1], rows[:3] + [rows[4], rows[3]] + rows[5:],
            rows + [dict(rows[0], subject="extra")],
            [dict(r, subject="other.xvd") if r["subject"] == "system.xvd" else r for r in rows],
            [dict(r, subject="HOST.XVD") if r["subject"] == "system.xvd" else r for r in rows],
        ]
        for index, change in (
                (4, dict(evidence={"rip": "0x11000", "vps": [False, *range(1, 8)]})),
                (6, dict(evidence=rows[4]["evidence"])), (8, dict(evidence={"vps": [0]})),
                (9, dict(subject="xbox")), (10, dict(reason="trusted")),
                (11, dict(reason="unknown")), (12, dict(status="IntegrityFailed")),
                (13, dict(subject="orphan.xvd")), (13, dict(evidence={})),
                (14, dict(status="CikUnwrapped")), (-1, dict(evidence={"verified": 46.0}))):
            changed = rows.copy()
            changed[index] = dict(rows[index], **change)
            invalid.append(changed)
        with patch.object(check_home.system_vbi, "inspect") as read:
            for case, records in enumerate(invalid):
                self.save(records)
                with self.subTest(case=case), self.assertRaises(ValueError):
                    check_home.assess(self.path, self.archive)
            read.assert_not_called()

    def test_missing_archive_cannot_produce_blocked_report(self):
        provider = Mock()
        with self.assertRaises(FileNotFoundError):
            check_home.assess(self.path, self.archive, provider=provider)
        provider.open_system_user_data.assert_not_called()

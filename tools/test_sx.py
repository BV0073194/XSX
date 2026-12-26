"""Check the Tier 1 host CLI wire format, ledger schema, and staging render."""
import contextlib
import io
import json
import re
import socket
import struct
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import patch

from tools import recover
from tools import sx


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def recv_all(connection) -> bytes:
    chunks = []
    while True:
        chunk = connection.recv(65536)
        if not chunk:
            break
        chunks.append(chunk)
    return b"".join(chunks)


def serve_once(files, framing):
    port = free_port()
    args = type("Args", (), {"host": "127.0.0.1", "port": port,
                             "framing": framing, "once": True})()
    captured = io.StringIO()
    with contextlib.redirect_stdout(captured):
        worker = threading.Thread(target=sx._serve_payloads, args=(args, files), daemon=True)
        worker.start()
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                time.sleep(0.02)
        else:
            raise AssertionError("file server never accepted a connection")
        with connection:
            data = recv_all(connection)
        worker.join(5)
    return data


def run_once(transcript: bytes):
    port = free_port()
    args = type("Args", (), {"host": "127.0.0.1", "port": port, "once": True,
                             "build": None, "route": "B"})()
    captured = io.StringIO()
    with contextlib.redirect_stdout(captured):
        worker = threading.Thread(target=sx._payload_listener, args=(args,), daemon=True)
        worker.start()
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                time.sleep(0.02)
        else:
            raise AssertionError("payload listener never accepted a connection")
        with connection:
            connection.sendall(transcript)
        worker.join(5)
    return captured.getvalue()


class FramingTests(unittest.TestCase):
    def test_legacy_framing_is_length_prefixed_without_names(self):
        stage2, run = b"stage2-bytes", b"run-bytes"
        data = serve_once([("stage2.bin", stage2), ("run.exe", run)], framing="legacy")
        expected = struct.pack(">I", len(stage2)) + stage2 + struct.pack(">I", len(run)) + run
        self.assertEqual(data, expected)

    def test_current_framing_carries_names_and_terminator(self):
        stage2, run = b"stage2-bytes", b"run-bytes"

        def frame(name, payload):
            encoded = name.encode("ascii")
            return struct.pack(">II", len(payload), len(encoded)) + encoded + payload

        data = serve_once([("stage2.bin", stage2), ("run.exe", run)], framing="current")
        self.assertEqual(data, frame("stage2.bin", stage2) + frame("run.exe", run) + b"\x00" * 8)

    def test_serve_defaults_to_the_framing_the_shipped_artifacts_speak(self):
        args = sx.build_parser().parse_args(["serve"])
        self.assertEqual(args.framing, "legacy")
        self.assertEqual(sx.build_parser().parse_args(["serve", "--legacy"]).framing, "legacy")
        self.assertEqual(sx.build_parser().parse_args(["serve", "--current"]).framing, "current")

    def test_shipped_network_shellcode_reads_four_byte_lengths_only(self):
        source = sx.resolve_autosave("B")
        if source is None:
            self.skipTest("gamescript_autosave_network.txt is not present")
        text = source.read_text(encoding="utf-8-sig")
        match = re.search(r"let pe_loader_code = \[(.*?)\]", text, re.S)
        self.assertIsNotNone(match)
        shellcode = bytes(int(item.strip(), 0) for item in match.group(1).split(",") if item.strip())
        self.assertIn(b"\x41\xb8\x04\x00\x00\x00", shellcode)
        self.assertNotIn(b"\x41\xb8\x08\x00\x00\x00", shellcode)

    def test_file_names_fit_the_stage1_network_limit(self):
        self.assertLess(len(b"stage2.bin"), sx.MAX_FILE_NAME)
        self.assertLess(len(b"run.exe"), sx.MAX_FILE_NAME)


class LedgerTests(unittest.TestCase):
    def setUp(self):
        self.temp = Path(tempfile.mkdtemp(prefix="sx-ledger-"))
        (self.temp / "logs").mkdir()
        self.log = self.temp / "logs" / "attempts.jsonl"
        self.patches = [patch.object(sx, "ROOT", self.temp), patch.object(sx, "LOG", self.log)]
        for item in self.patches:
            item.start()

    def tearDown(self):
        for item in self.patches:
            item.stop()

    def rows(self):
        if not self.log.is_file():
            return []
        return [json.loads(line) for line in self.log.read_text().splitlines() if line.strip()]

    def test_success_transcript_appends_a_section_five_row(self):
        run_once(b"Build number: 25398.4908\n"
                 b"Found likely kernel base: FFFFF80012340000\n"
                 b"Exploit succeeded! Running payload!\nS:\\> ")
        rows = self.rows()
        self.assertEqual(len(rows), 1)
        row = rows[0]
        self.assertEqual(set(row), {"ts", "build", "tier", "route", "attempt_n", "outcome",
                                    "duration_ms", "kernel_base", "payload_sha256", "notes"})
        self.assertEqual((row["tier"], row["route"], row["outcome"]), (1, "B", "pass"))
        self.assertEqual(row["build"], "25398.4908")
        self.assertEqual(row["kernel_base"], "FFFFF80012340000")
        self.assertIn("S:\\> prompt observed", row["notes"])

    def test_failure_transcript_appends_nothing(self):
        run_once(b"Exploit failed! Reboot your console and try again.\n")
        self.assertEqual(self.rows(), [])

    def test_success_is_recorded_when_the_transcript_cannot_be_written(self):
        with patch.object(Path, "write_text", side_effect=OSError("disk full")):
            run_once(b"Exploit succeeded! Running payload!\nS:\\> ")
        rows = self.rows()
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["outcome"], "pass")
        self.assertIn("transcript not saved", rows[0]["notes"])

    def test_success_creates_the_logs_directory_when_missing(self):
        (self.temp / "logs").rmdir()
        run_once(b"Exploit succeeded! Running payload!\nS:\\> ")
        rows = self.rows()
        self.assertEqual(len(rows), 1)
        self.assertIn("transcript logs", rows[0]["notes"])

    def test_next_attempt_number_skips_rows_without_an_integer_attempt(self):
        self.log.write_text(
            json.dumps({"ts": 1797762044.3, "outcome": "recovered"}) + "\n"
            + json.dumps({"attempt_n": 3, "outcome": "pass"}) + "\n"
            + json.dumps({"attempt_n": "4", "outcome": "pass"}) + "\n",
            encoding="utf-8")
        self.assertEqual(sx.next_attempt_number(), 4)


class StageTests(unittest.TestCase):
    def test_route_b_replaces_exactly_one_host_ip(self):
        source = Path(tempfile.mkdtemp(prefix="sx-stage-")) / "autosave.txt"
        source.write_bytes(b"\xef\xbb\xbfvar host_ip = \"1.2.3.4\"\n// var host_ip = \"9.9.9.9\"\n")
        rendered = sx.render_autosave(source, "192.168.1.35")
        self.assertTrue(rendered.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(rendered.count(b"192.168.1.35"), 1)
        self.assertIn(b'var host_ip = "192.168.1.35"', rendered)
        self.assertIn(b'// var host_ip = "9.9.9.9"', rendered)

    def test_route_b_rejects_a_script_without_a_host_ip(self):
        source = Path(tempfile.mkdtemp(prefix="sx-stage-")) / "autosave.txt"
        source.write_bytes(b"var other = 1\n")
        with self.assertRaises(ValueError):
            sx.render_autosave(source, "192.168.1.35")

    def test_host_ip_must_be_a_usable_ipv4_address(self):
        for value in ("127.0.0.1", "0.0.0.0", "224.0.0.1", "not-an-ip", "::1"):
            with self.subTest(value=value):
                self.assertFalse(sx.valid_host_ip(value))
        self.assertTrue(sx.valid_host_ip("192.168.1.35"))


class RecoverTests(unittest.TestCase):
    def test_failed_attempt_record_has_every_section_five_field(self):
        args = recover.parse_args(["--build", "25398.4478", "--route", "A"])
        record = recover.build_record(args, [])
        self.assertEqual(set(record), {"ts", "build", "tier", "route", "attempt_n", "outcome",
                                       "duration_ms", "kernel_base", "payload_sha256", "notes"})
        self.assertEqual((record["build"], record["tier"], record["route"], record["outcome"]),
                         ("25398.4478", 1, "A", "fail"))


class ArtifactTests(unittest.TestCase):
    def test_run_exe_is_the_exploit_not_a_stub(self):
        run = sx.resolve_run()
        if run is None:
            self.skipTest("out/run.exe has not been built")
        data = run.read_bytes()
        self.assertEqual(data[:2], b"MZ")
        self.assertIn(b"Collateral Damage", data)
        self.assertIn(b"Exploit succeeded! Running payload!", data)


if __name__ == "__main__":
    unittest.main()

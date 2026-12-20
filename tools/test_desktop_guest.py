"""Exercise desktop launch isolation, display and power control without starting QEMU."""
import io
import json
from pathlib import Path
import queue
import subprocess
import tempfile
import unittest
from unittest.mock import Mock, patch

from tools import desktop_guest as desktop


def fake_vm(*replies):
    vm = Mock(stdin=io.BytesIO(), stdout=io.BytesIO(
        b"".join(json.dumps(reply).encode() + b"\n" for reply in replies)))
    vm.poll.return_value = None
    return vm


class DesktopGuestTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "fake, build"
        for name in ("qemu/qemu-system-x86_64.exe", "qemu/share/edk2-x86_64-code.fd",
                     "ubuntu-xsx.qcow2", "recovery.ntfs", "m16/windows.qcow2"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"fixture")
        self.enterContext(patch.object(desktop, "BUILD", self.root))
        self.send = self.enterContext(patch.object(desktop, "send"))

    def test_fixed_guest_disks_are_disposable_and_offline(self):
        for profile in desktop.PROFILES:
            with self.subTest(profile=profile), patch.object(desktop.subprocess, "Popen") as start:
                desktop.run(profile, dry_run=True)
                start.assert_not_called()
                args, _ = desktop.launch_args(profile)
                for flag, value in (("-accel", "whpx"), ("-nic", "none"), ("-display", "none"),
                                    ("-qmp", "stdio"), ("-m", "6144" if profile == "windows" else "16384")):
                    self.assertEqual(args.count(flag), 1)
                    self.assertEqual(args[args.index(flag) + 1], value)
                self.assertIn("-nodefaults", args)
                self.assertIn("-S", args)
                self.assertEqual(args.count("qemu-xhci"), 1)
                self.assertEqual(args.count("usb-tablet"), 1)
                drives = [args[i + 1] for i, item in enumerate(args) if item == "-drive"]
                self.assertIn("format=qcow2,snapshot=on,", drives[0])
                self.assertIn("fake,, build", drives[0])
                self.assertEqual(len(drives), 1 if profile == "windows" else 3)
                self.assertTrue(all("readonly=on," in drive for drive in drives[1:]))
                self.assertTrue(drives[0].endswith("windows.qcow2" if profile == "windows" else "ubuntu-xsx.qcow2"))
                self.assertEqual("recovery.ntfs" in str(args), profile == "ubuntu")

    def test_desktop_input_allowlist_is_strict(self):
        for key in ("up", "ret", "tab", "backspace", "delete", *"abcdefghijklmnopqrstuvwxyz0123456789",
                    *(f"f{i}" for i in range(1, 13))):
            self.assertTrue(desktop.is_desktop_input("key " + key))
        vm = fake_vm()
        control = desktop.Qmp(vm)
        for command in (None, 0, b"key a", [], "", "stop", "pause", "key A", "key back", "key left ",
                        "key ctrl", "key alt", "key shift", "key f0", "key f13", "key aa", "key f1\n",
                        "click middle 2 3", "click left -1 0", "click right 0 +1", "click left 0 32768",
                        "click right 32768 1", "click left 0x1 02", "click right 1.0 2", "click left 1 2 3",
                        "click left 1 2\n", "click right 1 \u0661", "click left 1  2", "click left 1 " + "0" * 100):
            with self.subTest(command=command):
                self.assertFalse(desktop.is_desktop_input(command))
                control.send_input(command)
        self.assertEqual(vm.stdin.getvalue(), b"")

    def test_tablet_press_release_and_single_key_qcodes(self):
        for button in ("left", "right"):
            command = f"click {button} 32767 0"
            self.assertTrue(desktop.is_desktop_input(command))
            vm = fake_vm(*[{"return": {}}] * 3)
            control = desktop.Qmp(vm)
            control.send_input(command)
            control.send_input("key backspace")
            requests = [json.loads(raw) for raw in vm.stdin.getvalue().splitlines()]
            self.assertEqual([r["execute"] for r in requests], ["input-send-event", "input-send-event", "send-key"])
            self.assertEqual(requests[0]["arguments"]["events"], [
                {"type": "abs", "data": {"axis": "x", "value": 32767}},
                {"type": "abs", "data": {"axis": "y", "value": 0}},
                {"type": "btn", "data": {"button": button, "down": True}}])
            self.assertEqual(requests[1]["arguments"]["events"],
                             [{"type": "btn", "data": {"button": button, "down": False}}])
            self.assertEqual(requests[2]["arguments"]["keys"], [{"type": "qcode", "data": "backspace"}])

    def test_missing_disk_stops_before_launch(self):
        (self.root / "m16/windows.qcow2").unlink()
        with patch.object(desktop.subprocess, "Popen") as start:
            with self.assertRaisesRegex(FileNotFoundError, "windows.qcow2"):
                desktop.run("windows")
            with self.assertRaises(ValueError):
                desktop.run("other")
            start.assert_not_called()

    def test_stream_confirms_power_state_and_sends_only_allowed_keys(self):
        frame = b"P6\n1 1\n255\n\x11\x22\x33"
        (self.root / "screen.ppm").write_bytes(frame)
        ok = {"return": {}}
        running = {"return": {"running": True}}
        vm = fake_vm({"QMP": {}}, ok, {"event": "RESUME"}, ok, running, ok, ok,
                     ok, {"return": {"running": False}}, ok, running, ok)
        commands = Mock()
        commands.get.side_effect = ["key up", "key invalid", "pause", "key down", "click left 1 2", "resume", "stop"]
        with patch.object(desktop.time, "monotonic", return_value=1):
            desktop.stream(vm, self.root, commands)
        requests = [json.loads(line) for line in vm.stdin.getvalue().splitlines()]
        self.assertEqual([req["execute"] for req in requests],
                         ["qmp_capabilities", "cont", "query-status", "send-key", "screendump",
                          "stop", "query-status", "cont", "query-status", "screendump"])
        self.assertEqual(requests[3]["arguments"]["keys"], [{"type": "qcode", "data": "up"}])
        self.assertEqual(requests[4]["arguments"], {"filename": "screen.ppm", "format": "ppm"})
        self.assertEqual([call.args for call in self.send.call_args_list],
                         [("state", "running"), ("frame", frame), ("state", "paused"), ("state", "running")])

    def test_qmp_rejects_failures_and_missing_state_acknowledgements(self):
        for reply, error in (({"error": {"desc": "failed"}}, RuntimeError),
                             ({"return": {"running": False}}, RuntimeError),
                             ({}, ValueError)):
            vm = fake_vm({"QMP": {}}, {"return": {}}, {"return": {}}, reply)
            with self.subTest(reply=reply), self.assertRaises(error):
                desktop.stream(vm, self.root, queue.Queue())
        self.send.assert_not_called()

    def test_eof_stop_and_invalid_lines(self):
        for source in (b"", b"stop\n", b"stop\nkey up\n"):
            commands = queue.Queue()
            desktop.read_commands(io.BytesIO(source), commands)
            self.assertEqual(commands.get_nowait(), "stop")
            self.assertTrue(commands.empty())
        desktop.read_commands(io.BytesIO(b"x" * 129 + b"\n"), commands)
        self.assertIsInstance(commands.get_nowait(), ValueError)
        self.assertEqual(commands.get_nowait(), "stop")

    def test_cleanup_after_display_failure_and_qemu_timeout(self):
        vm = fake_vm()
        vm.wait.side_effect = [subprocess.TimeoutExpired("qemu", 3), 0]
        def fail(vm, work, commands):
            self.assertEqual((work / "firmware.fd").stat().st_size, 4 << 20)
            self.assertEqual(commands.get(timeout=2), "stop")
            (work / "screen.ppm").write_bytes(b"display")
            raise EOFError("Disconnected")
        with (patch.object(desktop.sys, "platform", "win32"),
              patch.object(desktop.sys, "stdin", Mock(buffer=io.BytesIO())),
              patch.object(desktop.subprocess, "Popen") as start,
              patch.object(desktop, "stream", side_effect=fail)):
            start.return_value.__enter__.return_value = vm
            with self.assertRaisesRegex(EOFError, "Disconnected"):
                desktop.run("windows")
        work = start.call_args.kwargs["cwd"]
        self.assertEqual(start.call_args.kwargs["env"]["TEMP"], str(work))
        self.assertFalse(work.exists())
        self.assertEqual(json.loads(vm.stdin.getvalue()), {"execute": "quit"})
        vm.kill.assert_called_once()
        self.assertEqual(vm.wait.call_count, 2)
        self.assertEqual((self.root / "m16/windows.qcow2").read_bytes(), b"fixture")


if __name__ == "__main__":
    unittest.main()

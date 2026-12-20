"""Display protocol and hidden desktop checks. No VM or firmware is started."""
import io
import json
from pathlib import Path
import queue
import subprocess
import sys
import time
import tkinter as tk
import unittest
import zlib
from types import SimpleNamespace
from unittest.mock import Mock, call, patch

from PIL import Image

from tools import check_home, vm_console, vm_guest, workstation


class DirectLaunchTests(unittest.TestCase):
    def test_direct_script_help_resolves_package_imports(self):
        root = Path(__file__).resolve().parents[1]
        result = subprocess.run(
            [sys.executable, "-B", str(root / "tools" / "workstation.py"), "--help"],
            cwd=root, capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("XSX Workstation", result.stdout)


class DisplayProtocolTests(unittest.TestCase):
    def test_dashboard_changes_pause_and_resume(self):
        rgbx = bytes((71, 109, 221, 255)) * (640 * 360)
        events = list(vm_console.dashboard_events(io.BytesIO(b"F" + rgbx + b"F" + rgbx + b"PR")))
        self.assertEqual(events[0], ("state", "running"))
        self.assertEqual(events[1][0], "frame")
        self.assertEqual(events[1][1].getpixel((639, 359)), (71, 109, 221))
        self.assertEqual(events[2:], [("state", "paused"), ("state", "running")])
        for invalid in (b"F" + rgbx[:-1], b"?"):
            with self.assertRaises(ValueError):
                list(vm_console.dashboard_events(io.BytesIO(invalid)))

    def test_guest_frame_and_following_message_remain_separate(self):
        pipe = io.BytesIO()
        rgb = b"\n\x00\xff\x01\x02\x03"
        with patch.object(vm_guest.sys, "stdout", SimpleNamespace(buffer=pipe)):
            vm_guest.send("state", "running")
            vm_guest.send("frame", b"P6\n2 1\n255\n" + rgb)
            vm_guest.send("log", "ready\n")
        pipe.seek(0)
        self.assertEqual(vm_console.read_message(pipe), ("state", "running"))
        kind, frame = vm_console.read_message(pipe)
        self.assertEqual((kind, frame.mode, frame.size, frame.tobytes()), ("frame", "RGB", (2, 1), rgb))
        self.assertEqual(vm_console.read_message(pipe), ("log", "ready\n"))
        self.assertIsNone(vm_console.read_message(pipe))

    def test_malformed_or_incomplete_messages_are_rejected(self):
        for data in (b'{"kind":"state","value":"running"}', b'{"kind":"state","value":"unknown"}\n',
                     b'{"kind":"frame","size":true}\n', b'{"kind":"frame","size":99999999}\n'):
            with self.subTest(data=data), self.assertRaises(ValueError):
                vm_console.read_message(io.BytesIO(data))

    def test_invalid_frame_geometry_and_incomplete_or_extra_data(self):
        valid = b"P6\n1 1\n255\nabc"
        packed = zlib.compress(valid)
        for data in (packed[:-1], packed + b"extra", zlib.compress(valid[:-1]), zlib.compress(valid + b"x"),
                     zlib.compress(b"P6\n4097 1\n255\n" + bytes(4097 * 3)), zlib.compress(b"P6\n0 1\n255\n")):
            header = json.dumps({"kind": "frame", "size": len(data)}).encode() + b"\n"
            with self.subTest(data=data), self.assertRaises(ValueError):
                vm_console.read_message(io.BytesIO(header + data))


class WorkstationTests(unittest.TestCase):
    def setUp(self):
        self.root = tk.Tk()
        self.root.withdraw()
        self.addCleanup(self.destroy_window)
        sessions = patch.object(workstation, "Session", side_effect=lambda profile: Mock(events=queue.SimpleQueue()))
        self.launch = sessions.start()
        self.addCleanup(sessions.stop)
        self.app = workstation.Workstation(self.root)
        self.app.select("m12")
        self.root.update_idletasks()
        self.app.buttons["on"].invoke()
        self.guest = self.app.session

    def destroy_window(self):
        for callback in self.root.tk.call("after", "info"):
            self.root.after_cancel(callback)
        self.root.destroy()

    def deliver(self, *events):
        for event in events:
            self.app.session.events.put(event)
        # Advance the normal polling loop without depending on wall-clock timing.
        self.root.after_cancel(self.app.poll_job)
        self.app.poll()

    def test_timer_report_is_scoped_to_the_running_linux_guest(self):
        app = self.app
        field = app.fields["ACPI timer"]
        ready = ("log", "ACPI_PM_READY\r\n")
        self.deliver(ready)
        self.assertEqual(field["text"], "—")
        self.deliver(("exit", 0))
        app.select("dashboard")
        app.start()
        self.deliver(("log", "no ACPI_PM_READY\n"))
        self.assertEqual(field["text"], "Checking…")
        self.deliver(ready, ("state", "running"))
        self.assertEqual(field["text"], "3.58 MHz")
        app.restart()
        self.deliver(ready)
        self.assertEqual(field["text"], "—")
        self.deliver(("exit", 0))
        self.assertEqual(field["text"], "Checking…")
        self.deliver(("exit", 1))
        self.assertEqual(field["text"], "—")

    def test_controller_only_drives_focused_running_dashboard(self):
        app = self.app
        read = Mock(return_value=(0, 0, 0))
        app.gamepad = workstation.Gamepad(read)
        with patch.object(app.display, "focus_get", return_value=app.display) as focus:
            self.deliver(("state", "running"))
            read.assert_not_called()
            self.deliver(("exit", 0))
            app.select("dashboard")
            app.start()
            self.deliver()
            read.assert_not_called()
            self.deliver(("state", "running"))
            self.assertEqual(app.fields["Controller"]["text"], "XInput 1")
            read.return_value = (8, 0, 0)
            self.deliver()
            self.deliver()
            guest = app.session
            guest.send.assert_called_once_with("key right")

            read.reset_mock()
            app.view("home")
            self.deliver()
            app.view("log")
            self.deliver()
            app.view("console")
            focus.return_value = self.root
            self.deliver()
            focus.return_value = app.display
            self.deliver(("state", "paused"))
            read.assert_not_called()
            self.assertEqual(app.fields["Controller"]["text"], "Inactive")
            read.return_value = (0x1000, 0, 0)
            self.deliver(("state", "running"))
            guest.send.assert_called_once_with("key right")
            read.return_value = (0, 0, 0)
            self.deliver()
            read.return_value = (0x1000, 0, 0)
            self.deliver()
            self.assertEqual(guest.send.call_args_list, [call("key right"), call("key ret")])
            self.deliver(("exit", 0))
            self.assertEqual(app.fields["Controller"]["text"], "—")

    def test_controls_follow_acknowledgements_and_gate_input(self):
        app = self.app
        app.start()
        self.launch.assert_called_once_with("m12")
        self.assertEqual(app.state, "starting")
        self.deliver(("state", "running"))
        app.entries["m11"].invoke()
        self.assertEqual(app.profile, "m12")
        key = SimpleNamespace(keysym="Up", state=0)
        app.keypress(key)
        app.buttons["pause"].invoke()
        self.assertEqual(app.state, "running")
        self.deliver(("state", "paused"))
        app.keypress(key)
        app.buttons["pause"].invoke()
        self.assertEqual(app.state, "paused")
        self.deliver(("state", "running"))
        app.buttons["off"].invoke()
        self.assertEqual(self.guest.send.call_args_list,
                         [call("key up"), call("pause"), call("resume"), call("stop")])
        self.deliver(("state", "stopped"), ("exit", 0))
        self.assertEqual(app.state, "off")
        app.entries["m11"].invoke()
        self.assertEqual(app.profile, "m11")

    def test_portrait_layout_preserves_controls_and_full_screen(self):
        app = self.app
        self.deliver(("state", "running"), ("frame", Image.new("RGB", (640, 360))))
        for width, row in ((1380, 1), (712, 3), (1000, 1)):
            app.layout(app.px(width), app.px(890))
            self.assertEqual(app.library.grid_info()["row"], row)
            self.assertEqual(app.hardware.winfo_manager(), "place" if row == 3 else "pack")
            self.assertEqual(app.session, self.guest)
            app.fullscreen()
            self.assertFalse(app.library.winfo_manager())
            app.fullscreen()
            self.assertEqual(app.library.grid_info()["row"], row)
            self.assertEqual(app.frame.size, (640, 360))
        app.layout(600, 372)
        self.assertFalse(app.library.winfo_manager())
        app.views["library"].invoke()
        self.assertEqual(app.library.grid_info()["row"], 2)
        app.views["console"].invoke()
        self.assertFalse(app.library.winfo_manager())
        self.assertEqual(app.display.winfo_manager(), "grid")
        self.guest.send.assert_not_called()

    def test_full_screen_keeps_the_console_attached_and_restores_it(self):
        self.deliver(("state", "running"), ("frame", Image.new("RGB", (640, 360))))
        self.app.fullscreen()
        self.root.update_idletasks()
        self.assertEqual(self.app.display.winfo_manager(), "place")
        self.assertEqual(self.app.display.place_info()["relwidth"], "1")
        self.app.keypress(SimpleNamespace(keysym="Escape", state=0))
        self.assertFalse(self.app.full)
        self.assertEqual(self.app.display.winfo_manager(), "grid")
        self.guest.send.assert_not_called()

    def test_home_review_uses_separate_display_and_clears_stale_result(self):
        app = self.app
        self.deliver(("state", "running"), ("frame", Image.new("RGB", (320, 180))))
        app.views["home"].invoke()
        view = app.home
        pixels = bytes((3, 7, 22)) * (1280 * 720)

        def run(archive, *, display, progress, **kwargs):
            progress("vm_services", "Verified clock samples")
            display(1, pixels)
            return dict(session="test/events.jsonl", research_stages=[1, 2, 3],
                        system_read=dict(status="ProviderUnavailable", matched_packages=46, reason="No provider."))

        def wait():
            limit = time.monotonic() + 3
            while view.stop:
                self.assertLess(time.monotonic(), limit)
                self.root.update()
                time.sleep(.01)

        with patch.object(check_home, "review_live", side_effect=run) as check:
            view.run_button.invoke()
            view.run_button.invoke()
            self.assertTrue(app.monitor_button.instate(["disabled"]))
            wait()
            check.assert_called_once()
        self.assertEqual(view.headline["text"], "Xbox Home blocked")
        self.assertEqual(view.fields["system"]["text"], "No provider")
        self.assertEqual(view.fields["execution"]["text"], "Not authorized")
        self.assertEqual(view.fields["platform"]["text"], "Unavailable")
        with patch("tools.home_view.messagebox.showinfo") as show:
            view.service_button.invoke()
            self.assertEqual(show.call_args.args[1], "Verified clock samples")
        self.assertEqual(app.frame.size, (320, 180))
        self.assertIs(app.session, self.guest)
        with patch.object(workstation.filedialog, "asksaveasfilename", return_value="temp.png"), \
                patch.object(Image.Image, "save", autospec=True) as save:
            app.capture()
            self.assertEqual(save.call_args.args[0].tobytes(), pixels)
        with patch.object(check_home, "review_live", side_effect=ValueError("Incomplete capture")):
            view.run_button.invoke()
            self.assertIsNone(view.result)
            self.assertIsNone(view.pixels)
            wait()
        self.assertEqual(view.headline["text"], "Check failed")
        self.assertIsNone(view.services)
        self.assertTrue(view.service_button.instate(["disabled"]))
        self.assertTrue(view.open_button.instate(["disabled"]))
        self.assertEqual(view.fields["media"]["text"], "—")
        self.assertFalse(app.monitor_button.instate(["disabled"]))
        app.views["console"].invoke()
        self.assertIs(app.session, self.guest)
        self.guest.send.assert_not_called()

    def test_live_display_and_capture_use_latest_native_pixels(self):
        app = self.app
        frame = Image.frombytes("RGB", (3, 2), bytes(range(18)))
        self.deliver(("state", "running"), ("frame", Image.new("RGB", (4, 3))), ("frame", frame))
        app.buttons["fit"].invoke()
        self.root.after_cancel(app.resize_job)
        app.draw()
        self.assertEqual((app.photo.width(), app.photo.height()), frame.size)
        output = io.BytesIO()
        with patch.object(workstation.filedialog, "asksaveasfilename", return_value=output):
            app.buttons["capture"].invoke()
        with Image.open(output) as saved:
            self.assertEqual((saved.format, saved.size, saved.tobytes()), ("PNG", frame.size, frame.tobytes()))
        self.deliver(("verified", "Checked"), ("error", "Display disconnected"), ("exit", 1))
        self.assertEqual(app.state, "failed")
        self.assertFalse(app.verified)
        self.assertIsNone(app.frame)
        self.assertEqual(app.buttons["capture"].cget("state"), "disabled")
        self.assertIn("Display disconnected", app.log.get("1.0", "end"))

    def test_restart_waits_for_exit_and_clears_old_session(self):
        self.deliver(("state", "running"), ("frame", Image.new("RGB", (1, 1))), ("verified", "Checked"))
        self.app.buttons["restart"].invoke()
        self.guest.send.assert_called_once_with("stop")
        self.assertEqual(self.launch.call_count, 1)
        self.deliver(("state", "stopped"), ("exit", 0), ("state", "paused"))
        self.assertEqual(self.launch.call_count, 2)
        self.assertIsNot(self.app.session, self.guest)
        self.assertEqual(self.app.state, "starting")
        self.assertIsNone(self.app.frame)
        self.assertFalse(self.app.verified)

    def test_close_during_restart_stops_once_and_does_not_relaunch(self):
        self.deliver(("state", "running"))
        self.app.restart()
        with patch.object(self.root, "destroy") as destroy:
            self.app.close()
            destroy.assert_not_called()
            self.deliver(("exit", 0))
            destroy.assert_called_once()
        self.guest.send.assert_called_once_with("stop")
        self.launch.assert_called_once_with("m12")
        self.assertIsNone(self.app.session)

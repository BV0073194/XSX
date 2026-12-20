"""Exercise the actual Workstation controls with local, inert guest queues."""
import queue
import tkinter as tk
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, call, patch
from PIL import Image

from tools import workstation


class WorkspaceTabs(unittest.TestCase):
    def setUp(self):
        self.root = tk.Tk()
        self.root.withdraw()
        self.app = workstation.Workstation(self.root)
        self.addCleanup(self.cleanup)
        sessions = patch.object(workstation, "Session", side_effect=lambda _: Mock(events=queue.SimpleQueue()))
        self.launch = sessions.start()
        self.addCleanup(sessions.stop)

    def cleanup(self):
        for callback in self.root.tk.call("after", "info"):
            self.root.after_cancel(callback)
        self.root.destroy()

    def deliver(self, guest, *events):
        for item in events:
            guest.session.events.put(item)
        self.app.poll_guest(guest)

    def test_every_profile_can_open_close_and_reopen_without_starting_a_guest(self):
        app = self.app
        self.assertEqual(app.tabs.order, ["start"])
        for key in workstation.PROFILES:
            with self.subTest(profile=key):
                app.activate(key)
                app.activate(key)
                self.assertEqual(app.tabs.order, ["start", key])
                app.tabs.crosses[key].invoke()
                self.assertEqual(app.tabs.current, "start")
                self.assertEqual(app.tabs.order, ["start"])
                app.entries[key].invoke()
                self.assertEqual(app.profile, key)
                app.close_tab()
        self.launch.assert_not_called()

    def test_tools_close_switch_and_return_to_home(self):
        app = self.app
        with patch.object(app.recovery, "refresh") as refresh:
            for key in ("home", "monitor", "approved", "log"):
                app.activate(key)
            refresh.assert_called_once_with()
        app.tabs.cycle(1)
        self.assertEqual(app.view_name, "start")
        app.tabs.cycle(-1)
        self.assertEqual(app.view_name, "log")
        app.tabs.close_others("log")
        self.assertEqual(app.tabs.order, ["start", "log"])
        app.tabs.crosses["log"].invoke()
        self.assertFalse(app.close_tab())
        self.assertEqual(app.tabs.order, ["start"])
        self.launch.assert_not_called()

    def test_two_consoles_keep_separate_frames_logs_and_power_controls(self):
        app = self.app
        app.launch("dashboard")
        a = app.guest
        app.launch("ssd")
        b = app.guest
        one, two = Image.new("RGB", (4, 6)), Image.new("RGB", (6, 4))
        self.deliver(a, ("state", "running"), ("frame", one), ("log", "only first"))
        self.deliver(b, ("state", "running"), ("frame", two), ("log", "only second"))
        app.pause()
        b.session.send.assert_called_once_with("pause")
        a.session.send.assert_not_called()
        app.activate("dashboard")
        self.assertIs(app.frame, one)
        app.view("log")
        self.assertIn("only first", app.log.get("1.0", "end"))
        self.assertNotIn("only second", app.log.get("1.0", "end"))
        app.activate("ssd")
        self.assertIs(app.frame, two)
        app.view("home")
        app.stop()
        self.assertEqual(b.session.send.call_count, 1)

    def test_close_running_tab_allows_cancel_detach_reopen_and_power_off(self):
        app = self.app
        app.launch("dashboard")
        guest = app.guest
        session = guest.session
        self.deliver(guest, ("state", "running"))
        with patch.object(workstation.messagebox, "askyesnocancel", side_effect=[None, False, True]):
            self.assertFalse(app.close_tab())
            self.assertEqual(app.tabs.current, "dashboard")
            self.assertTrue(app.close_tab())
            self.assertEqual(app.tabs.current, "start")
            session.send.assert_not_called()
            self.deliver(guest, ("log", "while hidden"))
            app.launch("dashboard")
            self.launch.assert_called_once_with("dashboard")
            self.assertIs(app.session, session)
            self.assertTrue(app.close_tab())
            session.send.assert_called_once_with("stop")
        self.deliver(guest, ("exit", 0))
        self.assertEqual(guest.state, "off")
        self.assertEqual(app.tabs.order, ["start"])

    def test_close_workstation_waits_for_every_exit_including_detached_guests(self):
        app = self.app
        app.launch("dashboard")
        a = app.guest
        app.launch("m12")
        b = app.guest
        with patch.object(workstation.messagebox, "askyesnocancel", return_value=False):
            app.close_tab("dashboard")
        with patch.object(self.root, "destroy") as destroy:
            app.close()
            a.session.send.assert_called_once_with("stop")
            b.session.send.assert_called_once_with("stop")
            a.session.events.put(("exit", 0))
            app.poll()
            destroy.assert_not_called()
            b.session.events.put(("exit", 0))
            app.poll()
            destroy.assert_called_once()

    def test_desktop_click_uses_image_bounds_and_ignores_letterboxing(self):
        app = self.app
        app.launch("ubuntu")
        self.deliver(app.guest, ("state", "running"), ("frame", Image.new("RGB", (640, 360))))
        app.fit.set(False)
        app.draw()
        x, y, _, _ = app.display.bbox("guest")
        with patch.object(app.display, "canvasx", side_effect=float), patch.object(app.display, "canvasy", side_effect=float):
            for dx, dy in ((0, -1), (640, 50), (0, 0), (639, 359)):
                app.pointer(SimpleNamespace(x=x + dx, y=y + dy), "left")
        self.assertEqual(app.session.send.call_args_list, [call("click left 0 0"), call("click left 32767 32767")])

"""Library controls exercised in an isolated scratch directory."""
from pathlib import Path
import struct
import subprocess
import tempfile
import tkinter as tk
import unittest
from unittest.mock import patch, Mock

from tools import machine_manager as manager, vm_library, workstation


class MachineControls(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        library = patch.object(vm_library, "LIBRARY_ROOT", root / "Machines")
        library.start()
        self.addCleanup(library.stop)
        tool = root / "qemu-img.exe"
        tool.touch()
        image_tool = patch.object(vm_library, "IMAGE_TOOL", tool)
        image_tool.start()
        self.addCleanup(image_tool.stop)
        image_run = patch.object(vm_library.subprocess, "run", side_effect=self.make_disk)
        image_run.start()
        self.addCleanup(image_run.stop)
        self.iso = root / "boot.iso"
        self.iso.write_bytes(b"test media")
        self.window = tk.Tk()
        self.window.withdraw()
        self.app = workstation.Workstation(self.window)
        self.addCleanup(self.close)

    @staticmethod
    def make_disk(args, **kwargs):
        disk = kwargs["cwd"] / args[-2]
        header = bytearray(104)
        struct.pack_into(">4sIQIIQ", header, 0, b"QFI\xfb", 3, 0, 0, 16,
                         int(args[-1][:-1]) << 30)
        disk.write_bytes(header)
        return subprocess.CompletedProcess(args, 0)

    def close(self):
        for callback in self.window.tk.call("after", "info"):
            self.window.after_cancel(callback)
        self.window.destroy()

    def create(self):
        item = manager.apply(vm_library.create_machine, "Temporary", self.iso, 2, 2048, 4)
        self.app.register(item)
        self.app.activate(item["id"])
        return item

    def test_only_two_protected_entries(self):
        self.assertEqual(workstation.PROTECTED, {"home", "dashboard"})
        app = self.app
        with (patch.object(workstation.messagebox, "showinfo") as info,
              patch.object(workstation.messagebox, "askokcancel") as confirm):
            for key in workstation.PROTECTED:
                app.start_page.table.focus(key)
                app.start_page.sync()
                for button in (app.start_page.remove, app.start_page.delete):
                    self.assertTrue(button.instate(["disabled"]))
                for action in ("remove", "delete"):
                    app.manage(action, key)
                self.assertTrue(app.start_page.table.exists(key))
            self.assertEqual(info.call_count, 4)
            confirm.assert_not_called()

    def test_vm_delete_cancel_and_confirm(self):
        item = self.create()
        key = item["id"]
        with patch.object(workstation.messagebox, "askokcancel", side_effect=[False, True]):
            self.app.manage("delete", key)
            self.assertTrue(item["disk"].is_file())
            self.app.manage("delete", key)
        self.assertFalse(item["disk"].parent.exists())
        self.assertNotIn(key, self.app.tabs.order)
        self.assertNotIn(key, self.app.guests)
        self.assertEqual(vm_library.list_removed(), [])
        self.assertEqual(self.iso.read_bytes(), b"test media")

    def test_remove_restore_and_eject(self):
        item = self.create()
        key = item["id"]
        with patch.object(workstation.messagebox, "askokcancel", return_value=True):
            self.app.manage("remove", key)
        self.assertTrue(item["disk"].is_file())
        self.assertEqual(vm_library.list_removed()[0]["id"], key)
        self.app.register(manager.apply(vm_library.restore_machine, key))
        self.app.register(manager.apply(vm_library.set_iso, key, None))
        self.app.activate(key)
        self.assertEqual(self.app.fields["Memory"]["text"], "2,048 MiB")
        self.assertIn("Ejected", self.app.tips["text"])
        self.assertTrue(item["disk"].is_file())
        self.assertEqual(self.iso.read_bytes(), b"test media")

    def test_running_blocks_media_remove_and_delete(self):
        item = self.create()
        guest = self.app.guest
        guest.session = Mock()
        guest.state = "running"
        self.app.shutdown()
        guest.session.send.assert_called_once_with("shutdown")
        with patch.object(workstation.messagebox, "showinfo") as info:
            for action in ("remove", "delete", "media"):
                self.app.manage(action, item["id"])
            self.assertEqual(info.call_count, 3)
        self.assertTrue(item["disk"].is_file())

    def test_builtin_registration_does_not_own_shared_images(self):
        with (patch.object(workstation.messagebox, "askokcancel", return_value=True),
              patch.object(vm_library, "delete_machine") as delete):
            self.app.manage("delete", "m11")
            delete.assert_not_called()
        self.assertEqual(manager.hidden_profiles(), {"m11"})
        self.assertNotIn("m11", self.app.entries)
        self.assertFalse(self.app.start_page.table.exists("m11"))

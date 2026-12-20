"""Check cold-boot isolation and evidence without running an emulator."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from firmware.signed import boot_display
from tools import vm_guest


class SsdGuestTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.folder = self.root / "m15/ssd"
        self.folder.mkdir(parents=True)
        self.digest = "AB" * 32
        self.record = self.folder / "digest.txt"
        self.record.write_text(self.digest, encoding="ascii")
        self.disk = self.folder / "internal.qcow2"
        self.disk.write_bytes(b"installed")

    def test_missing_install_or_invalid_digest_stops_before_boot(self):
        with self.assertRaisesRegex(FileNotFoundError, r"ssd-install\.cmd"):
            vm_guest.installed_digest(self.root / "absent")
        for malformed in ("", "AB", "!" * 64):
            self.record.write_text(malformed, encoding="ascii")
            with self.assertRaises(ValueError):
                vm_guest.installed_digest(self.folder)
        self.disk.unlink()
        with self.assertRaisesRegex(ValueError, "Incomplete M15 installation"):
            vm_guest.installed_digest(self.folder)

    def test_ssd_uses_only_a_disposable_disk_and_installed_digest(self):
        info = json.dumps({"virtual-size": 10**12, "format": "qcow2"})
        with (patch.object(vm_guest.sys, "platform", "linux"),
              patch.object(vm_guest, "BUILD", self.root),
              patch.object(vm_guest, "EMULATOR", self.root / "qemu"),
              patch.object(vm_guest, "OVMF", self.root / "OVMF.fd"),
              patch.object(vm_guest.shutil, "which", return_value="qemu-img"),
              patch.object(vm_guest.subprocess, "check_output", return_value=info),
              patch.object(vm_guest.subprocess, "run") as check,
              patch.object(vm_guest.subprocess, "Popen") as start,
              patch.object(vm_guest, "send"), patch.object(vm_guest, "stream") as stream):
            vm_guest.EMULATOR.touch()
            vm_guest.OVMF.write_bytes(b"firmware")
            vm_guest.run("ssd", dry_run=True)
            start.assert_not_called()
            check.assert_not_called()

            def check_copy(vm, work, tag, digest):
                self.assertEqual((tag, digest), ("M15", self.digest))
                copy = work / self.disk.name
                self.assertFalse(copy.samefile(self.disk))
                self.assertEqual(copy.read_bytes(), self.disk.read_bytes())
                copy.write_bytes(b"changed by guest")

            stream.side_effect = check_copy
            vm_guest.run("ssd")
        args = start.call_args.args[0]
        stream.assert_called_once()
        self.assertEqual(args.count("-drive"), 1)
        self.assertIn("nvme,drive=internal,serial=XSX15LAB,bootindex=1", args)
        self.assertIn("if=none,id=internal,format=qcow2,file=internal.qcow2", args)
        self.assertEqual(args[args.index("-smp") + 1], "8")
        self.assertEqual(args[args.index("-m") + 1], "3072")
        self.assertEqual(args[args.index("-cpu") + 1], "max")
        self.assertEqual(check.call_args.args[0][:2], ["qemu-img", "check"])
        self.assertFalse(start.call_args.kwargs["cwd"].exists())
        self.assertEqual(self.disk.read_bytes(), b"installed")

    def test_reject_nonstandalone_or_wrong_capacity(self):
        for attrs in ({"virtual-size": 1}, {"format": "raw"}, {"backing-filename": "other"},
                      {"format-specific": {"data": {"data-file": "other"}}}):
            info = json.dumps({"format": "qcow2", "virtual-size": 10**12, **attrs})
            with (self.subTest(attrs=attrs), patch.object(vm_guest.subprocess, "check_output", return_value=info),
                  patch.object(vm_guest.subprocess, "run") as check, self.assertRaisesRegex(ValueError, "standalone")):
                vm_guest.cold_drive(self.folder, self.root)
            check.assert_not_called()

    def test_cold_boot_requires_full_trace_and_cold_frame(self):
        markers = ["Modified kernel rejected", "Signed kernel verified", self.digest, "M15 kernel entry",
                   "M15 ExitBootServices OK", "M15 INT3 resumed", "8 OF 8 PROCESSORS ONLINE",
                   *(f"CPU {i}" for i in range(8)), "PRIMARY AND BACKUP GPT VERIFIED",
                   "SOURCE    INTERNAL SSD", "COLD BOOT COMPLETE    SIGNED KERNEL ONLINE", "M15 SSD PASS"]
        trace = "\n".join(markers)
        with (patch.object(boot_display, "read_frame", return_value=(1280, 800, b"rgb")),
              patch.object(boot_display, "verify_frame") as check):
            vm_guest.verify("M15", trace, self.digest, b"frame")
            check.assert_called_once_with("cold", 1280, 800, b"rgb")
            for marker in markers:
                with self.subTest(marker=marker), self.assertRaises(ValueError):
                    vm_guest.verify("M15", trace.replace(marker, ""), self.digest, b"frame")
            with self.assertRaises(ValueError):
                vm_guest.verify("M15", trace + "\nM15 INSTALL PASS", self.digest, b"frame")
            check.side_effect = ValueError("bad display")
            with self.assertRaisesRegex(ValueError, "bad display"):
                vm_guest.verify("M15", trace, self.digest, b"frame")

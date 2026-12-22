"""Check registration and recovery using only isolated temporary state."""
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools import vm_library as library


class LibraryTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.iso = self.root / "Local, boot media.ISO"
        self.iso.write_bytes(b"read-only fixture")
        self.library = self.root / "Machines"
        tool = self.root / "qemu-img.exe"
        tool.touch()
        self.enterContext(patch.object(library, "LIBRARY_ROOT", self.library))
        self.enterContext(patch.object(library, "IMAGE_TOOL", tool))
        self.image = self.enterContext(patch.object(library.subprocess, "run", side_effect=self.make_disk))

    def make_disk(self, args, **kwargs):
        disk = kwargs["cwd"] / args[-2]
        self.assertFalse(disk.exists())
        self.assertEqual(disk.name, "disk.qcow2")
        self.assertNotIn(str(self.iso), args)
        self.assertNotIn("shell", kwargs)
        header = bytearray(104)
        struct.pack_into(">4sIQIIQ", header, 0, b"QFI\xfb", 3, 0, 0, 16, int(args[-1][:-1]) << 30)
        disk.write_bytes(header)
        return subprocess.CompletedProcess(args, 0)

    def create(self, **kwargs):
        library.create_machine("Research", self.iso, dry_run=True, **kwargs)
        return library.create_machine("Research", self.iso, **kwargs)

    def test_dry_run_does_not_create_or_update_files(self):
        self.assertEqual(library.list_machines(), [])
        preview = library.create_machine("Research", self.iso, dry_run=True)
        self.assertEqual((preview["cpus"], preview["memory_mb"], preview["disk_gb"]), (8, 16384, 128))
        self.assertFalse(self.library.exists())
        self.image.assert_not_called()
        vm = self.create()
        library.set_iso(vm["id"], None, dry_run=True)
        library.remove_machine(vm["id"], dry_run=True)
        self.assertEqual(library.load_machine(vm["id"]), vm)

    def test_remove_restore_preserve_efi_and_disk(self):
        vm = self.create(cpus=4, memory_mb=4096, disk_gb=48)
        key = vm["id"]
        self.assertRegex(key, r"^ws-[a-f0-9]{32}$")
        self.assertEqual(vm["disk"], self.library / key / "disk.qcow2")
        self.assertEqual(library.list_machines(), [vm])
        variables = vm["disk"].with_name("uefi-vars.fd")
        variables.write_bytes(b"boot state")
        before = vm["disk"].read_bytes()
        library.remove_machine(key, dry_run=True)
        library.remove_machine(key)
        self.assertEqual(library.list_machines(), [])
        self.assertEqual(library.list_removed(), [vm])
        with self.assertRaises(ValueError):
            library.load_machine(key)
        library.restore_machine(key, dry_run=True)
        self.assertEqual(library.list_removed(), [vm])
        self.assertEqual(library.restore_machine(key), vm)
        self.assertEqual(library.load_machine(key), vm)
        self.assertEqual(library.list_removed(), [])
        self.assertEqual(vm["disk"].read_bytes(), before)
        self.assertEqual(variables.read_bytes(), b"boot state")
        self.assertEqual(self.iso.read_bytes(), b"read-only fixture")
        self.image.assert_called_once()

    def test_missing_media_can_be_ejected_and_replaced(self):
        vm = self.create()
        key = vm["id"]
        self.iso.unlink()
        self.assertEqual(library.list_machines(), [vm])
        with self.assertRaises(FileNotFoundError):
            library.load_machine(key)
        library.set_iso(key, None, dry_run=True)
        library.set_iso(key, None)
        self.assertIsNone(library.load_machine(key)["iso"])
        another = self.root / "replacement.iso"
        another.write_bytes(b"another disk")
        library.set_iso(key, another, dry_run=True)
        library.set_iso(key, another)
        self.assertEqual(library.load_machine(key)["iso"], another)
        self.image.assert_called_once()

    def test_reject_invalid_id_settings_media_and_name(self):
        for key in (None, "dashboard", "../vm", "ws-" + "a" * 32 + "/../second", "ws-" + "G" * 32):
            with self.subTest(key=key), self.assertRaises(ValueError):
                library.remove_machine(key, dry_run=True)
        for settings in ({"cpus": True}, {"cpus": 0}, {"cpus": 65}, {"memory_mb": "4096"},
                         {"memory_mb": 0}, {"disk_gb": -1}, {"disk_gb": 16.5}):
            with self.subTest(settings=settings), self.assertRaises(ValueError):
                library.create_machine("VM", self.iso, dry_run=True, **settings)
        for name in (None, "", "../something", "line\nbreak", "a" * 65):
            with self.subTest(name=name), self.assertRaises(ValueError):
                library.create_machine(name, self.iso, dry_run=True)
        empty = self.root / "empty.iso"
        empty.touch()
        for media in (None, "relative.iso", "http://example.test/vm.iso", empty, self.root / "disk.txt",
                      self.root / "absent.iso", r"\\remote\share\file.iso"):
            with self.subTest(media=media), self.assertRaises((OSError, ValueError)):
                library.create_machine("VM", media, dry_run=True)
        self.image.assert_not_called()
        self.assertFalse(self.library.exists())

    def test_malformed_registration_rejected(self):
        vm = self.create()
        path = vm["disk"].with_name("machine.json")
        valid = json.loads(path.read_text(encoding="utf-8"))
        for edits in ({"disk": str(self.iso)}, {"args": ["-s"]}, {"id": "ws-" + "0" * 32},
                      {"removed": 0}, {"cpus": False}, {"iso": "file.iso"}):
            with self.subTest(edits=edits):
                path.write_text(json.dumps({**valid, **edits}), encoding="utf-8")
                self.assertEqual(library.list_machines(), [])
                with self.assertRaises(ValueError):
                    library.load_machine(vm["id"])
        for text in ("[]", "{", '{"id":"one","id":"two"}', " " * 65537):
            path.write_text(text, encoding="utf-8")
            with self.assertRaises(ValueError):
                library.load_machine(vm["id"])

    def test_reject_external_backing_and_hardlinked_disks(self):
        vm = self.create()
        disk = vm["disk"]
        original = disk.read_bytes()
        for offset, value in ((0, 0), (15, 42), (19, 5), (31, 1), (79, 4)):
            with self.subTest(offset=offset):
                changed = bytearray(original)
                changed[offset] = value
                disk.write_bytes(changed)
                with self.assertRaises(ValueError):
                    library.load_machine(vm["id"])
        disk.write_bytes(original)
        os.link(disk, self.root / "second.qcow2")
        with self.assertRaises(ValueError):
            library.load_machine(vm["id"])

    def test_failure_does_not_publish_partial_disks_or_replace_existing_ones(self):
        vm = self.create()
        with self.assertRaises(ValueError):
            library.create_machine(" RESEARCH ", self.iso, dry_run=True)
        self.image.side_effect = None
        self.image.return_value = subprocess.CompletedProcess([], 1, stderr=b"cannot allocate")
        library.create_machine("New", self.iso, dry_run=True)
        with self.assertRaisesRegex(OSError, "cannot allocate"):
            library.create_machine("New", self.iso)
        self.assertEqual(list(self.library.iterdir()), [vm["disk"].parent])
        self.assertEqual(library.load_machine(vm["id"]), vm)
        self.assertEqual(self.image.call_count, 2)

    def test_delete_stopped_active_or_removed_vm_preserves_iso_and_siblings(self):
        vm = self.create()
        key = vm["id"]
        variables = vm["disk"].with_name("uefi-vars.fd")
        variables.write_bytes(b"EFI state")
        lock = variables.with_name("power.lock")
        library.create_machine("Sibling", self.iso, dry_run=True)
        other = library.create_machine("Sibling", self.iso)
        library.delete_machine(key, dry_run=True)
        self.assertTrue(variables.exists())
        self.assertFalse(lock.exists())
        library.delete_machine(key)
        self.assertFalse(variables.parent.exists())
        self.assertEqual(library.list_machines(), [other])
        library.remove_machine(other["id"], dry_run=True)
        library.remove_machine(other["id"])
        library.delete_machine(other["id"], dry_run=True)
        library.delete_machine(other["id"])
        self.assertEqual(library.list_removed(), [])
        self.assertEqual(self.iso.read_bytes(), b"read-only fixture")

    def test_delete_rejects_unknown_profiles_files_directories_and_links(self):
        vm = self.create()
        key = vm["id"]
        folder = vm["disk"].parent
        for forbidden in ("dashboard", "windows", "m11", "ssd", "../" + key, key + "/.."):
            with self.subTest(profile=forbidden), self.assertRaises(ValueError):
                library.delete_machine(forbidden, dry_run=True)
        unexpected = folder / "keep.iso"
        unexpected.write_bytes(b"not ours")
        with self.assertRaises(ValueError):
            library.delete_machine(key, dry_run=True)
        self.assertEqual(unexpected.read_bytes(), b"not ours")
        unexpected.unlink()
        variables = folder / "uefi-vars.fd"
        variables.mkdir()
        with self.assertRaises(ValueError):
            library.delete_machine(key, dry_run=True)
        variables.rmdir()
        os.link(self.iso, variables)
        with self.assertRaises(ValueError):
            library.delete_machine(key, dry_run=True)
        self.assertEqual(self.iso.read_bytes(), b"read-only fixture")
        self.assertTrue(vm["disk"].is_file())

    @unittest.skipUnless(os.name == "nt", "Workstation uses msvcrt locks on Windows.")
    def test_active_power_lock_blocks_delete(self):
        import msvcrt
        vm = self.create()
        key = vm["id"]
        lock = vm["disk"].with_name("power.lock")
        with lock.open("a+b") as backend:
            msvcrt.locking(backend.fileno(), msvcrt.LK_NBLCK, 1)
            with self.assertRaisesRegex(OSError, "Power off"):
                library.delete_machine(key, dry_run=True)
            self.assertEqual(library.load_machine(key), vm)
        library.delete_machine(key, dry_run=True)
        library.delete_machine(key)
        self.assertFalse(vm["disk"].parent.exists())

    def standalone_image(self, path, size=3 << 29):
        data = bytearray(1024)
        struct.pack_into(">4sIQIIQI", data, 0, b"QFI\xfb", 3, 0, 0, 9, size, 0)
        struct.pack_into(">I", data, 100, 104)
        path.write_bytes(data)
        return data

    def test_detect_images_only_inspects_selected_folder_and_supported_files(self):
        source = self.root / "Portable, OS.QCOW2"
        valid = self.standalone_image(source)
        nested = self.root / "deeper"
        nested.mkdir()
        self.standalone_image(nested / "nested.qcow2")
        self.standalone_image(self.root / "wrong.vmdk")
        (self.root / "fake.vhd").write_bytes(valid)
        for offset, bit in ((15, 8), (19, 5), (79, 4), (35, 1)):
            invalid = bytearray(valid)
            invalid[offset] = bit
            file = self.root / f"invalid-{offset}.qcow2"
            file.write_bytes(invalid)
            with self.assertRaises(ValueError):
                library.import_machine("VM", file, dry_run=True)
        self.assertEqual(library.detect_images(self.root), [source])
        self.image.assert_not_called()
        self.assertFalse(self.library.exists())

    def test_vhd_rejects_differencing_parent_records(self):
        def checksum(data, offset):
            struct.pack_into(">I", data, offset, 0)
            struct.pack_into(">I", data, offset, 0xffffffff - sum(data))

        footer = bytearray(512)
        footer[:8] = b"conectix"
        struct.pack_into(">IQ", footer, 12, 0x10000, 512)
        struct.pack_into(">Q4xI", footer, 48, 1 << 30, 3)
        checksum(footer, 64)
        header = bytearray(1024)
        header[:16] = b"cxsparse" + b"\xff" * 8
        checksum(header, 36)
        path = self.root / "dynamic.vhd"
        path.write_bytes(footer + header + bytes(2048) + footer)
        self.assertEqual(library.detect_images(self.root), [path])
        header[576] = 1
        checksum(header, 36)
        path.write_bytes(footer + header + bytes(2048) + footer)
        self.assertEqual(library.detect_images(self.root), [])
        with self.assertRaises(ValueError):
            library.import_machine("VM", path, dry_run=True)
        self.image.assert_not_called()

    def test_import_creates_private_copy_with_exact_capacity_and_no_iso(self):
        source = self.root / "example.qcow2"
        before = self.standalone_image(source)

        def convert(args, **kwargs):
            self.assertEqual(args[1:], ["convert", "-q", "-f", "qcow2", "-O", "qcow2",
                                        str(source), "disk.qcow2"])
            (kwargs["cwd"] / "disk.qcow2").write_bytes(before)
            return subprocess.CompletedProcess(args, 0)

        self.image.side_effect = convert
        plan = library.import_machine("Portable", source, dry_run=True)
        self.assertFalse(plan["disk"].exists())
        self.image.assert_not_called()
        vm = library.import_machine("Portable", source)
        self.assertEqual((vm["cpus"], vm["memory_mb"], vm["iso"]), (8, 16384, None))
        self.assertEqual((vm["disk_gb"], vm["disk_bytes"]), (2, 3 << 29))
        self.assertEqual(library.load_machine(vm["id"]), vm)
        self.assertFalse(vm["disk"].samefile(source))
        library.delete_machine(vm["id"], dry_run=True)
        library.delete_machine(vm["id"])
        self.assertEqual(source.read_bytes(), before)

    def test_failed_conversion_never_registers_a_vm(self):
        source = self.root / "example.qcow2"
        before = self.standalone_image(source)
        self.image.side_effect = None
        self.image.return_value = subprocess.CompletedProcess([], 1, stderr=b"not readable")
        library.import_machine("Portable", source, dry_run=True)
        with self.assertRaisesRegex(OSError, "not readable"):
            library.import_machine("Portable", source)
        self.assertEqual(list(self.library.iterdir()), [])
        self.assertEqual(source.read_bytes(), before)

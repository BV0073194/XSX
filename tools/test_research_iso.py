"""Check the boot catalog and guest-media boundaries without starting a VM."""
import struct
import unittest
from unittest.mock import MagicMock, patch

from tools import research_iso as iso


class ResearchIsoTests(unittest.TestCase):
    def test_uefi_catalog_preserves_the_exact_fat_image(self):
        fat = bytearray(16 << 20)
        fat[510:512] = b"\x55\xaa"
        fat[-8:] = b"end-mark"
        image = iso.iso_image(fat)
        pvd = memoryview(image)[16 * 2048:17 * 2048]
        self.assertEqual(pvd[:7], b"\x01CD001\x01")
        self.assertEqual(int.from_bytes(pvd[80:84], "little") * 2048, len(image))
        self.assertEqual(int.from_bytes(pvd[84:88], "big") * 2048, len(image))
        self.assertEqual(pvd[128:132], b"\0\x08\x08\0")
        record = memoryview(image)[17 * 2048:18 * 2048]
        self.assertEqual(record[:30], b"\0CD001\x01EL TORITO SPECIFICATION")
        catalog = struct.unpack_from("<I", record, 71)[0] * 2048
        self.assertEqual(image[catalog:catalog + 2], b"\x01\xef")
        self.assertEqual(image[catalog + 30:catalog + 32], b"\x55\xaa")
        self.assertEqual(sum(struct.unpack_from("<16H", image, catalog)) & 0xffff, 0)
        flags, media, count, lba = struct.unpack_from("<BB4xHI", image, catalog + 32)
        self.assertEqual((flags, media, count * 512), (0x88, 0, len(fat)))
        self.assertEqual(memoryview(image)[lba * 2048:], fat)

    def test_missing_boot_marker_or_truncation_stops_packaging(self):
        for data in (bytearray(16 << 20), bytearray(512)):
            with self.assertRaises(ValueError):
                iso.iso_image(data)

    def test_non_cd_or_extra_drives_are_rejected_before_running(self):
        cd = dict(device="cd", removable=True, inserted={"ro": True})
        disk = dict(device="disk", removable=False, inserted={"ro": False})
        for drives in ([cd, disk], [disk], [], [dict(cd, inserted={"ro": False})]):
            with (self.subTest(drives=drives), patch.object(iso.subprocess, "Popen") as process,
                  patch.object(iso, "qmp_reply", return_value={"QMP": {}}),
                  patch.object(iso, "qmp", side_effect=[{}, drives]) as qmp):
                with self.assertRaisesRegex(RuntimeError, "read-only CD"):
                    iso.boot(MagicMock(), False, "unused")
                self.assertEqual([call.args[1] for call in qmp.call_args_list], ["qmp_capabilities", "query-block"])
                process.assert_called_once()

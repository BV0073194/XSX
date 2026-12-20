"""Deterministic controller tests. No hardware, VM or window required."""
import unittest
from unittest.mock import Mock

from tools.gamepad import Gamepad


class GamepadTests(unittest.TestCase):
    def setUp(self):
        self.now = 0.0
        self.slots = {2: (0, 0, 0)}
        self.read = Mock(side_effect=self.slots.get)
        self.pad = Gamepad(self.read, clock=lambda: self.now)

    def sample(self, buttons=0, x=0, y=0):
        self.slots[2] = (buttons, x, y)
        return self.pad.poll(True)

    def test_discovery_edges_and_allowed_keys(self):
        self.assertEqual(self.sample(), ())
        self.assertEqual(self.pad.slot, 2)
        self.assertEqual(self.read.call_count, 3)
        self.assertEqual(self.sample(0xCFF0), ())  # Other buttons have no actions.
        for bit, action in ((1, "up"), (2, "down"), (4, "left"), (8, "right"),
                            (0x1000, "ret"), (0x2000, "back")):
            self.assertEqual(self.sample(bit), ("key " + action,))
            self.assertEqual(self.sample(bit), ())
            self.assertEqual(self.sample(), ())
        self.assertEqual(self.sample(0x1008), ("key right", "key ret"))

    def test_neutral_required_after_connect_and_focus_return(self):
        self.assertEqual(self.sample(0x1000), ())
        self.assertEqual(self.sample(x=12000), ())
        self.assertEqual(self.sample(x=25000), ())
        self.assertEqual(self.sample(), ())
        self.assertEqual(self.sample(0x1000), ("key ret",))
        self.read.reset_mock()
        self.assertEqual(self.pad.poll(False), ())
        self.read.assert_not_called()
        self.assertEqual(self.sample(0x2000), ())
        self.assertEqual(self.sample(), ())
        self.assertEqual(self.sample(0x2000), ("key back",))

    def test_stick_hysteresis_and_digital_overlap(self):
        self.sample()
        self.assertEqual(self.sample(x=15999), ())
        self.assertEqual(self.sample(x=18000), ("key right",))
        self.assertEqual(self.sample(x=11000), ())
        self.assertEqual(self.sample(x=21000), ())
        self.assertEqual(self.sample(8, x=7000), ())
        self.assertEqual(self.sample(), ())
        self.assertEqual(self.sample(x=-32768, y=32767), ("key up", "key left"))
        self.assertEqual(self.sample(y=-25000), ("key down",))

    def test_conflicts_and_partial_release_do_not_trigger(self):
        self.sample()
        self.assertEqual(self.sample(0x3003 | 4, x=25000), ())
        self.assertEqual(self.sample(0x1001, x=20000), ())
        self.assertEqual(self.sample(), ())
        self.assertEqual(self.sample(0x1001, x=20000), ("key up", "key right", "key ret"))

    def test_disconnect_backoff_and_reconnect_with_held_button(self):
        self.sample()
        self.slots.clear()
        self.read.reset_mock()
        self.assertEqual(self.pad.poll(True), ())
        self.assertIsNone(self.pad.slot)
        self.read.assert_called_once_with(2)
        self.now = 1.49
        self.assertEqual(self.pad.poll(True), ())
        self.read.assert_called_once_with(2)
        self.now = 1.5
        self.assertEqual(self.pad.poll(True), ())
        self.assertEqual(self.read.call_count, 5)
        self.slots[0] = (0x1000, 0, 0)
        self.now = 2.99
        self.assertEqual(self.pad.poll(True), ())
        self.assertEqual(self.read.call_count, 5)
        self.now = 3.0
        self.assertEqual(self.pad.poll(True), ())
        self.assertEqual(self.pad.slot, 0)
        self.slots[0] = (0, 0, 0)
        self.assertEqual(self.pad.poll(True), ())
        self.slots[0] = (0x1000, 0, 0)
        self.assertEqual(self.pad.poll(True), ("key ret",))

    def test_invalid_sample_and_read_error_clear_connection(self):
        for sample in ((1, 0), (-1, 0, 0), (65536, 0, 0), (1, -32769, 0),
                       (1, 0, 32768), (True, 0, 0), "bad", OSError("offline")):
            with self.subTest(sample=sample):
                pad = Gamepad(Mock(side_effect=[(0, 0, 0), sample]))
                self.assertEqual(pad.poll(True), ())
                self.assertEqual(pad.slot, 0)
                self.assertEqual(pad.poll(True), ())
                self.assertIsNone(pad.slot)

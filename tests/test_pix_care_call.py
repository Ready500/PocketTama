import io
import struct
import unittest

from qt_session import QtSession


class CareCallTests(unittest.TestCase):
    def setUp(self):
        self.out = io.BytesIO()
        self.session = QtSession(io.BytesIO(), self.out)
        self.ram = bytearray(0x3000)
        struct.pack_into("<I", self.ram, 8, 0x30000100)

    def dispatch(self, event, flags=5, party=False):
        struct.pack_into("<H6xH", self.ram, 0x100, flags, event)
        self.session.care_dispatch(self.ram, party)

    def test_preview_other_sound_and_combined_call(self):
        struct.pack_into("<4I", self.ram, 0x1ee4, 898, 0, 898, 0)
        self.dispatch(13, 1)
        self.dispatch(8)
        self.assertEqual(self.out.getvalue(), b"")
        self.dispatch(13)
        self.session.care_flush(self.ram, False)
        self.assertEqual(self.out.getvalue(), struct.pack("<cIHH", b"N", 4, 898, 898))

    def test_party_replay_rechecks_both_slots(self):
        self.session.replay_remaining = 100
        struct.pack_into("<4I", self.ram, 0x2010, 597, 0, 897, 0)
        self.dispatch(14, party=True)
        self.assertEqual(self.out.getvalue(), b"")
        self.session.replay_remaining = 0
        struct.pack_into("<4I", self.ram, 0x2010, 0, 0, 300, 0)
        self.session.care_flush(self.ram, True)
        self.assertEqual(self.out.getvalue(), struct.pack("<cIHH", b"N", 4, 0, 300))

    def test_ignored_or_acknowledged_call(self):
        for seconds, flag in [(0, 0), (100, 1), (901, 0)]:
            self.session.replay_remaining = 100
            self.dispatch(13)
            self.session.replay_remaining = 0
            struct.pack_into("<4I", self.ram, 0x1ee4, seconds, flag, 72, 0)
            self.session.care_flush(self.ram, False)
            self.assertEqual(self.out.getvalue(), b"")

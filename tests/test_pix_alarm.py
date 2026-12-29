# SPDX-License-Identifier: GPL-3.0-or-later
import unittest
from datetime import datetime
from i2c import ClockRegisters


from pix_alarm import sleep_clock, due_ms


class AlarmTests(unittest.TestCase):
    def setUp(self):
        self.clock = ClockRegisters(datetime(2024, 2, 28, 23, 59, 59))
        self.clock.pending = 0
        self.clock.subseconds = 999
        self.reg = self.clock.registers
        self.reg[1] = 2
        self.reg[9:11] = bytes([0, 0])

    def test_midnight(self):
        self.assertEqual(sleep_clock(self.clock, 2000), (1, True))
        self.assertEqual(self.reg[1:6], bytes([10, 0, 0, 0, 0x29]))

    def test_manual_wake_before_alarm(self):
        self.clock.subseconds = 123
        self.assertEqual(sleep_clock(self.clock, 876), (876, False))
        self.assertEqual(self.reg[1], 2)
        self.assertEqual(sleep_clock(self.clock, 1), (1, True))

    def test_timer(self):
        self.reg[1] = 1
        self.reg[9:11] = bytes([128, 128])
        self.reg[14:16] = bytes([0x82, 223])
        self.assertEqual(sleep_clock(self.clock, 222000), (222000, False))
        self.assertEqual(self.reg[15], 1)
        self.assertEqual(sleep_clock(self.clock, 1000), (1, True))
        self.assertEqual(self.reg[1], 5)

    def test_unsupported(self):
        for index, value in ((0, 32), (1, 10), (2, 128), (9, 0x0a),
                             (10, 0x24), (11, 1), (14, 0x82)):
            old = self.reg[index]
            self.reg[index] = value
            before = bytes(self.reg)
            with self.assertRaises(ValueError):
                sleep_clock(self.clock, 1000)
            self.assertEqual(before, bytes(self.reg))
            self.reg[index] = old

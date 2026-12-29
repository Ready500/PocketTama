import io
import unittest
from datetime import datetime, timedelta
from unittest.mock import patch

from i2c import ClockRegisters
from qt_session import QtSession


class DeviceClockTest(unittest.TestCase):
    def setUp(self):
        self.q = QtSession(io.BytesIO(), io.BytesIO())
        self.q.device_sync = True
        self.date = datetime(2026, 3, 29, 1, 59, 59)
        self.rtc = ClockRegisters(self.date)
        self.rtc.pending = 0

    def check_gap(self, seconds):
        before = bytes(self.rtc.registers)
        with patch("qt_session.datetime", wraps=datetime) as local:
            local.now.return_value = self.date + timedelta(seconds=seconds)
            self.q.align_clock(self.rtc, 10000)
        self.assertEqual(bytes(self.rtc.registers), before)

    def test_spring_change_queues_board_time_once(self):
        self.check_gap(3600)
        self.assertEqual(self.q.replay_remaining, 3600000)
        self.check_gap(3600)
        self.assertEqual(self.q.replay_remaining, 3600000)
        self.assertEqual(self.q.pace(37), 37)
        self.assertEqual(self.q.replay_remaining, 3599963)

    def test_backward_time_stretches_pacing_only(self):
        self.check_gap(-3600)
        self.assertGreater(self.q.slow_until, 10000)
        self.assertEqual(self.q.replay_remaining, 0)

    def test_pending_elapsed_and_invalid_dates(self):
        self.q.deferred_ticks = 600
        self.check_gap(300)
        self.assertEqual(self.q.replay_remaining, 0)
        self.q.deferred_ticks = 0
        self.check_gap(86400 * 365)
        self.assertEqual(self.q.replay_remaining, 0)

    def test_pause_transfer_and_fast_forward(self):
        for owner, field, value in [(self.q, "paused", True), (self.rtc, "transfer_active", True),
                                    (self.q, "speed", 2), (self.q, "parked", True)]:
            old = getattr(owner, field)
            setattr(owner, field, value)
            self.check_gap(30)
            self.assertEqual(self.q.replay_remaining, 0)
            setattr(owner, field, old)

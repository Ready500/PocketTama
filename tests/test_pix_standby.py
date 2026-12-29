# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with the packaged Pix Python runtime."""
import io
import os
import threading
import time
import unittest

from qt_session import QtSession, HEADER, BLANK_FRAME


class Clock:
    ticks = 0

    def tick(self, elapsed):
        self.ticks += elapsed


class StandbyTest(unittest.TestCase):
    def test_alarm_wakes_without_shutter(self):
        from i2c import ClockRegisters
        self.clock = ClockRegisters()
        self.clock.registers[1] = 1
        self.clock.registers[14:] = bytes([0x82, 1])
        self.clock.subseconds = 950
        self.session.alarm_wake = True
        self.session.arm_wake()
        worker = self.sleep_device()
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertEqual(self.clock.registers[1], 5)
        self.assertEqual(self.clock.seconds_elapsed, 1)
        self.assertFalse(self.session.consume_shutter)
        self.assertEqual(self.session.alarm_extension[-1], 0)

    def test_replay_stops_at_daily_alarm(self):
        from i2c import ClockRegisters
        from datetime import datetime
        rtc = ClockRegisters(datetime(2024, 2, 28, 23, 59, 59))
        rtc.registers[1] = 2
        rtc.registers[9:11] = bytes([0, 0])
        rtc.subseconds = 125
        self.session.alarm_wake = True
        self.session.arm_wake()
        self.session.replay_remaining = 10000
        self.session.standby(rtc, self.saved.set)
        self.assertEqual(self.session.replay_remaining, 9125)
        self.assertEqual(rtc.registers[1:6], bytes([10, 0, 0, 0, 0x29]))

    def test_live_sleep_queues_elapsed_before_shutter(self):
        from i2c import ClockRegisters
        from unittest.mock import patch
        rtc = ClockRegisters()
        w = self.session
        with patch("qt_session.time.monotonic", side_effect=[100, 3700]):
            worker = threading.Thread(target=w.standby,
                                      args=(rtc, self.saved.set), daemon=True)
            worker.start()
            self.assertTrue(self.saved.wait(2))
            with w.commands:
                w.sleeping = False
                w.commands.notify()
            worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertEqual(w.deferred_ticks, 3600000)
        self.assertEqual(rtc.seconds_elapsed, 0)
        w.apply_clock_gap(rtc, w.clock_ticks + 1)
        self.assertEqual(w.replay_remaining, 3600000)

    def setUp(self):
        reader, writer = os.pipe()
        self.input = os.fdopen(reader, 'rb', buffering=0)
        self.writer = os.fdopen(writer, 'wb', buffering=0)
        self.session = QtSession(self.input, io.BytesIO())
        self.session.frame = bytes([123]) * len(BLANK_FRAME)
        self.clock = Clock()
        self.saved = threading.Event()
        self.reader = threading.Thread(target=self.session.receive, daemon=True)
        self.reader.start()

    def tearDown(self):
        self.writer.close()
        self.reader.join(2)
        self.input.close()

    def send(self, kind, data=b''):
        self.writer.write(HEADER.pack(kind, len(data)) + data)

    def sleep_device(self):
        self.saved.clear()
        worker = threading.Thread(target=self.session.standby,
                                  args=(self.clock, self.saved.set), daemon=True)
        worker.start()
        self.assertTrue(self.saved.wait(2))
        self.assertEqual(self.session.presented_pixels, BLANK_FRAME)
        return worker

    def test_shutter_during_power_down(self):
        self.session.arm_wake()
        self.send(b'B', bytes([3]))
        self.send(b'K', bytes([8]))
        with self.session.commands:
            self.assertTrue(self.session.commands.wait_for(lambda: not self.session.sleeping, 2))
        worker = self.sleep_device()
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertEqual(self.session.sample_inputs(500), 0)

    def test_latched_replay_keeps_balance(self):
        self.session.start_replay(3600000)
        self.session.arm_wake()
        self.session.standby(self.clock, self.saved.set)
        self.assertEqual(self.clock.ticks, 0)
        self.assertEqual(self.session.replay_remaining, 3600000)
        self.assertFalse(self.session.sleeping)
        self.assertEqual(self.session.sample_inputs(500), 0)

    def test_late_held_shutter_does_not_wake_twice(self):
        first = self.sleep_device()
        self.send(b'B', bytes([3]))
        first.join(2)
        self.assertFalse(first.is_alive())
        self.session.reset_board()
        second = self.sleep_device()
        self.saved.clear()
        # Deliver the held level after the board has gone back to sleep.
        self.send(b'K', bytes([8]))
        self.send(b'K', bytes([0]))
        self.send(b'V')
        self.assertTrue(self.saved.wait(2))
        with self.session.commands:
            self.assertTrue(self.session.sleeping)
        self.send(b'K', bytes([8]))
        second.join(2)
        self.assertFalse(second.is_alive())

    def test_two_cycles(self):
        for _ in range(2):
            worker = self.sleep_device()
            self.saved.clear()
            self.send(b'B', bytes([1]))
            self.send(b'V')
            self.assertTrue(self.saved.wait(2))
            self.assertTrue(worker.is_alive())
            time.sleep(.04)
            self.send(b'B', bytes([3]))
            self.send(b'K', bytes([8]))
            self.send(b'K', bytes([0]))
            worker.join(2)
            self.assertFalse(worker.is_alive())
            self.assertEqual(self.session.presented_pixels, BLANK_FRAME)
            self.session.reset_board()
            self.assertIsNone(self.session.frame)
            self.assertIsNone(self.session.realtime_start)
            self.assertFalse(self.session.closed.is_set())
            self.assertEqual(self.session.sample_inputs(500), 0)
            self.session.frame = bytes([123]) * len(BLANK_FRAME)
            self.assertEqual(self.session.presented_pixels, self.session.frame)
        self.assertEqual(self.clock.ticks, 0)
        self.assertGreater(self.session.deferred_ticks, 0)

    def test_override_and_shutdown(self):
        worker = self.sleep_device()
        self.send(b'L', bytes([1]))
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertTrue(self.session.keep_lcd)
        self.session.standby(self.clock, self.saved.set)
        self.session.keep_lcd = False
        self.session.replay_remaining = 100
        self.session.standby(self.clock, self.saved.set)
        self.session.replay_remaining = 0
        worker = self.sleep_device()
        self.send(b'Q')
        worker.join(2)
        self.assertFalse(worker.is_alive())

    def test_library_resume_keeps_live_state_and_pending_replay(self):
        self.session.start_replay(600)
        self.send(b'H')
        with self.session.commands:
            self.assertTrue(self.session.commands.wait_for(lambda: self.session.parked, 2))
        worker = threading.Thread(target=self.session.service_controls, args=(self.saved.set,))
        worker.start()
        self.assertTrue(self.saved.wait(2))
        self.assertTrue(worker.is_alive())
        self.send(b'H', (1200).to_bytes(4, 'little'))
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertEqual(self.session.replay_remaining, 1800)
        self.assertFalse(self.session.closed.is_set())

    def test_library_return_during_power_down(self):
        self.session.arm_wake()
        self.send(b'H')
        self.send(b'H', (2700).to_bytes(4, 'little'))
        with self.session.commands:
            self.assertTrue(self.session.commands.wait_for(lambda: self.session.resume_ticks == 2700, 2))
        worker = self.sleep_device()
        self.assertEqual(self.clock.ticks, 0)
        self.assertEqual(self.session.resume_ticks, 2700)
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertFalse(self.session.sleeping)

    def test_library_resume_wakes_latched_board_after_catchup(self):
        self.session.arm_wake()
        worker = self.sleep_device()
        self.saved.clear()
        self.send(b'H')
        self.assertTrue(self.saved.wait(2))
        before = self.clock.ticks
        self.saved.clear()
        self.send(b'H', (60000).to_bytes(4, 'little'))
        self.send(b'V')
        self.assertTrue(self.saved.wait(2))
        self.assertEqual(self.clock.ticks, before)
        self.assertEqual(self.session.resume_ticks, 60000)
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertFalse(self.session.sleeping)
        self.assertEqual(self.session.sample_inputs(500), 0)

    def test_pause_blocks_wake(self):
        worker = self.sleep_device()
        self.saved.clear()
        self.send(b'P', bytes([1]))
        self.send(b'B', bytes([3]))
        self.send(b'V')
        self.assertTrue(self.saved.wait(2))
        self.assertTrue(self.session.sleeping)
        self.send(b'P', bytes([0]))
        self.send(b'K', bytes([8]))
        worker.join(2)
        self.assertFalse(worker.is_alive())
        self.assertEqual(self.session.sample_inputs(500), 0)


if __name__ == '__main__':
    unittest.main()

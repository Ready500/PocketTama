# SPDX-License-Identifier: GPL-3.0-or-later
"""Interactive Pix timing must not depend on key presses or LCD content."""
import io
import struct
import unittest
from unittest.mock import patch

from qt_session import QtSession, HEADER
from pwm_audio import pwm_tick, PWM_AMPLITUDE, SAMPLES_PER_TICK
from viewer import BLANK_FRAME, WindowSession


class TestTiming(unittest.TestCase):
    def test_replay_follows_board_even_across_rtc_reads_and_pause(self):
        from i2c import ClockRegisters
        w = QtSession(io.BytesIO(), io.BytesIO())
        rtc = ClockRegisters()
        gap = 64 * 3600000 + 123
        w.start_replay(gap)
        rtc.begin_read()
        rtc.tick(w.pace(995))
        rtc.tick(w.pace(1005))
        rtc.end_transfer()
        self.assertEqual(rtc.seconds_elapsed, 1)
        self.assertEqual(rtc.subseconds, 5)
        w.resume_ticks = 125
        w.service_controls(None, rtc)
        self.assertEqual(w.replay_remaining, gap - 1005 + 125)
        with patch("qt_session.time.monotonic", return_value=999999999):
            self.assertEqual(w.pace(1006), 1)
        self.assertEqual(w.replay_remaining, gap - 1006 + 125)

    def test_short_gap_runs_each_tick(self):
        from i2c import ClockRegisters
        w = QtSession(io.BytesIO(), io.BytesIO())
        rtc = ClockRegisters()
        with patch("qt_session.time.monotonic", return_value=1):
            w.start_replay(1600)
            for tick in range(1, 1601):
                self.assertEqual(w.pace(tick), 1)
            self.assertEqual(w.replay_remaining, 0)

    def test_early_checkpoint_waits_for_boot(self):
        from i2c import ClockRegisters
        session = QtSession(io.BytesIO(), io.BytesIO())
        rtc = ClockRegisters()
        session.queue_clock_gap(60000, True)
        session.clock_ready(1000)
        session.apply_clock_gap(rtc, 9499)
        self.assertEqual(rtc.seconds_elapsed, 0)
        session.apply_clock_gap(rtc, 9500)
        self.assertEqual(session.replay_remaining, 60000)

    def test_clock_gap_after_continue(self):
        from i2c import ClockRegisters
        session = QtSession(io.BytesIO(), io.BytesIO())
        rtc = ClockRegisters()
        session.queue_clock_gap(64*3600000, True)
        session.apply_clock_gap(rtc, 10000)
        self.assertEqual(rtc.seconds_elapsed, 0)
        session.clock_ready(10001)
        session.clock_ready(10100)
        session.apply_clock_gap(rtc, 10250)
        self.assertEqual(rtc.seconds_elapsed, 0)
        rtc.begin_read()
        session.apply_clock_gap(rtc, 10251)
        self.assertEqual(rtc.seconds_elapsed, 0)
        rtc.end_transfer()
        session.apply_clock_gap(rtc, 10252)
        self.assertEqual(session.deferred_ticks, 0)
        self.assertEqual(session.replay_remaining, 64*3600000)
        for i in range(1, 4501):
            rtc.tick(session.pace(i))
        session.apply_clock_gap(rtc, 13000)
        self.assertEqual(rtc.seconds_elapsed, 4)
        self.assertEqual(session.replay_remaining, 64*3600000 - 4500)

    def test_no_deadline_jump_for_long_resume(self):
        from i2c import ClockRegisters
        session = QtSession(io.BytesIO(), io.BytesIO())
        rtc = ClockRegisters()
        session.resume_ticks = 2591999123
        with patch("qt_session.time.monotonic", return_value=3):
            session.service_controls(None, rtc)
            rtc.tick(session.pace(37))
        with patch("qt_session.time.monotonic", return_value=5.1):
            rtc.tick(session.pace(38))
        self.assertEqual(session.replay_remaining, 2591999123 - 38)
        self.assertEqual(rtc.seconds_elapsed*1000+rtc.subseconds, 38)

    def test_no_gap_on_new_pet(self):
        session = QtSession(io.BytesIO(), io.BytesIO())
        session.queue_clock_gap(86400000, False)
        self.assertEqual(session.deferred_ticks, 0)

    def test_monitor_reports_dispatched_interrupts_and_modeled_time(self):
        output = io.BytesIO()
        session = QtSession(io.BytesIO(), output)
        self.assertFalse(session.timing_enabled)
        session.timing_enabled = True
        with patch("qt_session.time.monotonic", return_value=2.5):
            for tick in (0, 999, 1000):
                session.timing_sample(tick, 16000000, 18, 96000000, 911)
        packet = HEADER.pack(b"T", 32)
        payload = struct.Struct("<QQQQ")
        self.assertEqual(output.getvalue(), b"".join(
            packet + payload.pack(t, 3000000, 911, 2500000) for t in (0, 1000)))
        for field, value in (("speed", 2), ("paused", True), ("parked", True),
                             ("replay_remaining", 100)):
            with patch.object(session, field, value):
                session.timing_sample(2000, 1, 18, 96000000, 0)
        self.assertEqual(len(output.getvalue()), 2 * (HEADER.size + payload.size))

    def test_pix_firmware_systick_and_board_second(self):
        from clock_domains import ClockDomains, DEFAULT_CLOCK_HZ
        self.assertEqual(DEFAULT_CLOCK_HZ, 96_000_000)
        clocks = ClockDomains(DEFAULT_CLOCK_HZ, DEFAULT_CLOCK_HZ, 18)
        clocks.write(4, 0x176ff, 0)
        clocks.write(0, 7, 0)
        for ms in range(1, 1001):
            step = clocks.timer_deadline
            self.assertEqual(step, clocks.board_deadline)
            self.assertEqual(clocks.board_elapsed(step), 1)
            clocks.timer_elapsed(step)
            self.assertEqual(clocks.board_ticks, ms)
        self.assertLess(abs(step * 18 - DEFAULT_CLOCK_HZ), 18)

    def test_panel_rate_and_sleep(self):
        from lcd import ColorLcd
        panel = ColorLcd()
        panel.command(0x11)
        panel.command(0x29)
        panel.command(0xb1)
        for value in (5, 58, 58):
            panel.data_byte(value)
        self.assertEqual(panel.scan_cycles, 12300)
        self.assertEqual(sum(panel.scan_due(t) for t in range(12301)), 850)
        panel.pending_scanout = b'old'
        panel.command(0x10)
        panel.command(0x11)
        self.assertIsNone(panel.pending_scanout)
        self.assertFalse(panel.scan_due(50000))
        self.assertTrue(panel.scan_due(50015))
        self.assertFalse(panel.scan_due(50015))

    def test_panel_and_transfer_irq_are_independent(self):
        from graphics import GraphicsMemory, LCD_CONTROL
        from lcd import ColorLcd
        panel = ColorLcd()
        panel.command(0x11)
        panel.command(0x29)
        transfer = GraphicsMemory.__new__(GraphicsMemory)
        transfer.control_byte = lambda address: int(address == LCD_CONTROL + 1)
        transfer.next_refresh = None
        transfer.refresh_pending = transfer.hblank_pending = False
        transfer.tick(0)
        self.assertFalse(panel.scan_due(0))
        transfer.tick(9)
        self.assertTrue(transfer.refresh_pending)
        self.assertFalse(transfer.irq_pending())
        self.assertFalse(panel.scan_due(9))
        transfer.control_byte = lambda address: 2
        self.assertTrue(transfer.irq_pending())
        transfer.acknowledge(None, None, None, 4, 2, None)
        transfer.tick(15)
        self.assertTrue(panel.scan_due(15))
        self.assertFalse(transfer.irq_pending())

    def test_normal_scanout_keeps_every_change_and_filters_duplicates(self):
        for enabled in (False, True):
            w = QtSession(None, io.BytesIO())
            w.speed_fix = enabled
            frames = []
            w.emit = lambda kind, data: frames.append((kind, data))
            with patch("qt_session.time.monotonic", return_value=10):
                for pixels in (b'a', b'b', b'b', b'c'):
                    self.assertTrue(w.frame_due())
                    w.publish_ppu_frame(pixels)
                self.assertEqual(frames, [(b'F', x) for x in (b'a', b'b', b'c')])
                w.replay_remaining = 100
                self.assertFalse(w.frame_due())

    def test_display_deadline_across_skipped_ticks(self):
        from graphics import GraphicsMemory, DISPLAY_TICK_INTERVAL as period
        display = GraphicsMemory.__new__(GraphicsMemory)
        display.control_byte = lambda address: 1
        display.next_refresh = None
        display.refresh_pending = False
        display.tick(100)
        display.tick(100 + period - 1)
        self.assertFalse(display.refresh_pending)
        display.tick(100 + period + 1)
        self.assertTrue(display.refresh_pending)
        display.refresh_pending = False
        display.tick(100 + period + 2)
        self.assertFalse(display.refresh_pending)
        display.control_byte = lambda address: 0
        display.tick(100 + period * 3)
        self.assertIsNone(display.next_refresh)
        self.assertFalse(display.refresh_pending)

    def test_late_scanout_keeps_input_and_board_pacing(self):
        w = QtSession(None, io.BytesIO())
        w.realtime_start = 10
        with patch("qt_session.time.monotonic") as clock, patch.object(w.closed, "wait") as wait, \
                patch("qt_session.time.sleep") as sleep:
            clock.return_value = 10.045
            self.assertTrue(w.frame_due())
            self.assertEqual(w.pace(2), 2)
            clock.return_value = 10.065
            self.assertTrue(w.frame_due())
            w.touch_mask = 1
            self.assertEqual(w.sample_inputs(3), 1)
            self.assertTrue(w.frame_due())
            w.sample_inputs(4)
            self.assertTrue(w.frame_due())
            self.assertEqual(w.pace(22), 20)
            wait.assert_not_called()
            w.pace(24)
            self.assertAlmostEqual((sleep if sleep.called else wait).call_args.args[0], .002)
            self.assertEqual(w.clock_ticks, 24)

    def test_short_stalls_preserve_deadlines_and_all_frames(self):
        out = io.BytesIO()
        w = QtSession(None, out)
        w.realtime_start = 10
        with patch("qt_session.time.monotonic", return_value=10.035):
            for tick in range(20, 36):
                w.pace(tick)
                w.present(bytes([tick]))
        self.assertEqual(w.realtime_start, 10)
        self.assertEqual(out.getvalue(), b"".join(HEADER.pack(b"F", 1) + bytes([i])
                                                  for i in range(20, 36)))

    def test_timed_media_after_stall(self):
        out = io.BytesIO()
        w = QtSession(None, out)
        w.timed_output = True
        w.realtime_start = 10
        with patch("qt_session.time.monotonic", return_value=10.22):
            w.pace(20)
            self.assertAlmostEqual(w.realtime_start, 10.2)
            w.present(b"rgb")
            w.audio(b"ab")
        self.assertEqual(out.getvalue(), HEADER.pack(b"f", 11) + (20).to_bytes(8, "little") + b"rgb"
                         + HEADER.pack(b"a", 10) + (20).to_bytes(8, "little") + b"ab")

    def test_interactive_clock_checks_odd_ticks_without_advancing_guest(self):
        w = QtSession(None, io.BytesIO())
        w.realtime_start = 10
        w.interactive_until = 11
        with patch("qt_session.time.monotonic", return_value=10), patch.object(w.closed, "wait") as wait:
            self.assertEqual(w.pace(7), 7)
            self.assertAlmostEqual(wait.call_args.args[0], .007)
            w.speed_fix = False
            self.assertEqual(w.pace(9), 2)
            self.assertEqual(wait.call_count, 1)

    def test_integral_clock_steps_preserve_phase(self):
        from clock_domains import ClockDomains
        for hz, timer_hz, cycles in ((96000000, 96000000, 40), (1000001, 2000002, 5)):
            fast, reference = (ClockDomains(hz, timer_hz, cycles) for _ in range(2))
            now = 0
            for offset, value in ((4, 518), (0, 7), (4, 799), (8, 0), (0, 3)):
                for clock in (fast, reference):
                    clock.write(offset, value, now)
                reference.timer_step = reference.board_step = 0
                if not fast.control:
                    continue
                for step in range(20):
                    now = min(fast.timer_deadline, fast.board_deadline)
                    if step == 11:
                        now += 5000
                    self.assertEqual(fast.timer_elapsed(now), reference.timer_elapsed(now))
                    self.assertEqual(fast.board_elapsed(now), reference.board_elapsed(now))
                    for attr in ("timer_edge", "timer_deadline", "board_deadline", "board_ticks"):
                        self.assertEqual(getattr(fast, attr), getattr(reference, attr))

    def test_system_and_external_interrupt_priorities_are_independent(self):
        from boot_probe import store_priority
        priorities = bytearray(80)
        store_priority(priorities, 0xe000ed20, 4, 0xffff0000)
        store_priority(priorities, 0xe000e40a, 1, 0x20)
        self.assertEqual(len(priorities), 80)
        self.assertEqual(priorities[14:16], b"\xff\xff")
        # A BASEPRI of 0x30 must mask both scheduler exceptions.
        self.assertTrue(all(p >= 0x30 for p in priorities[14:16]))
        self.assertEqual(priorities[26], 0x20)
        store_priority(priorities, 0xe000ed23, 1, 0xf0)
        self.assertEqual(priorities[14:16], b"\xff\xf0")
        store_priority(priorities, 0xe000ed18, 2, 0x2010)
        self.assertEqual(priorities[4:6], b"\x10\x20")
        self.assertEqual(sum(bool(p) for p in priorities), 5)

    def test_reset_request_consumed_once(self):
        session = QtSession(None, io.BytesIO())
        session.input = unittest.mock.Mock()
        packet = io.BytesIO(HEADER.pack(b"Z", 0))
        with patch("qt_session.os.read", side_effect=lambda fd, n: packet.read(n)):
            session.receive()
        self.assertTrue(session.reset_requested)
        session.reset_board()
        self.assertFalse(session.reset_requested)

    def test_speed_fix_toggles_without_changing_guest_speed(self):
        for enabled in (False, True):
            session = QtSession(None, io.BytesIO())
            self.assertTrue(session.speed_fix)
            session.input = unittest.mock.Mock()
            packet = io.BytesIO(HEADER.pack(b"D", 1) + bytes([enabled]))
            with patch("qt_session.os.read", side_effect=lambda fd, n: packet.read(n)):
                session.receive()
            self.assertEqual(session.speed_fix, enabled)
            self.assertEqual(session.speed, 1)

    def test_pwm_release_and_packet_continuity(self):
        from pwm_audio import PwmAudio, EDGE_SAMPLES, BLOCK_TICKS
        from unittest.mock import Mock
        import struct

        def render(split):
            packets = []
            audio = PwmAudio(Mock(), 1, packets.append)
            audio.control, audio.output = 1, 2
            audio.period, audio.compare = 9100, 900
            for i in range(BLOCK_TICKS - 1):
                audio.tick()
                if split:
                    audio.flush()
            phase = audio.phase
            audio.control = audio.period = audio.compare = audio.phase = 0
            audio.tick()
            after, wave = pwm_tick(9100, 900, phase)
            self.assertEqual(audio.tail, (9100, 900, after))
            self.assertEqual(audio.phase, 0)
            for _ in range(BLOCK_TICKS):
                audio.tick()
            audio.flush()
            if not split:
                self.assertEqual(list(map(len, packets)), [2*BLOCK_TICKS*SAMPLES_PER_TICK]*2)
            raw = b''.join(packets)
            return struct.unpack('<%dh' % (len(raw)//2), raw), wave

        pcm, wave = render(False)
        self.assertEqual(pcm, render(True)[0])
        start = (BLOCK_TICKS-1)*SAMPLES_PER_TICK
        tail = [x*(EDGE_SAMPLES-i-1)//EDGE_SAMPLES for i,x in enumerate(wave)]
        for i in range(4, len(tail)):
            self.assertEqual(pcm[start+i], (sum(x*w for x,w in zip(
                tail[i-4:i+1], (1,4,6,4,1)))+8)//16)
        self.assertFalse(any(pcm[start+EDGE_SAMPLES+4:]))

    def test_pwm_output_calibration(self):
        # A 2 kHz tone with 10% duty has a similar level to the setup keys.
        _, pcm = pwm_tick(6000, 600, 0)
        self.assertEqual(len(pcm), SAMPLES_PER_TICK)
        rms = (sum(x*x for x in pcm) / len(pcm)) ** 0.5
        self.assertTrue(5000 < rms < 6500, rms)
        self.assertLess(PWM_AMPLITUDE, 32768)
        for duty in (1, 100, 3000, 5999):
            _, samples = pwm_tick(6000, duty, 0)
            self.assertLessEqual(max(map(abs, samples)), PWM_AMPLITUDE)

    def test_qt_late_frames_do_not_pause_board_audio(self):
        session = QtSession(None, io.BytesIO())
        session.realtime_start = 1.0
        session.emulated_ticks = 40
        session.last_changed_frame_time = 2.0
        with patch("viewer.time.monotonic", return_value=2.0), patch.object(session.closed, "wait") as wait:
            session.publish_ppu_frame(b"new")
            self.assertEqual(session.frame, b"new")
            wait.assert_not_called()

    def test_virtual_time_at_every_speed(self):
        for speed in (1, 2, 4, 5, 10, 30, 60, 0):
            with self.subTest(speed=speed):
                w = QtSession(None, io.BytesIO())
                w.speed = speed
                with patch("qt_session.time.monotonic", return_value=100), patch.object(w.closed, "wait") as wait:
                    self.assertEqual(sum(w.pace(t) for t in (1, 7, 8, 24)), 24)
                    if speed:
                        self.assertAlmostEqual(wait.call_args.args[0], .024 / speed)
                    else:
                        wait.assert_not_called()
                    self.assertEqual(w.take_clock_ticks(), 0)
                    w.speed = 1
                    self.assertEqual(w.pace(32), 8)
                    self.assertAlmostEqual(wait.call_args.args[0], .008 if speed != 1 else .032)

    def test_replay_is_unpaced_and_discards_old_input(self):
        for speed in (0, 1, 2, 60):
            w = QtSession(None, io.BytesIO())
            w.speed = speed
            w.touch_mask = 1
            w.queue_swipe(1)
            w.presses.put(3)
            w.start_replay(8000)
            with patch.object(w.closed, "wait") as wait:
                for tick in range(8, 8001, 8):
                    self.assertEqual(w.pace(tick), 8)
                    self.assertEqual(w.sample_inputs(tick), 0)
                wait.assert_not_called()
            self.assertEqual(w.speed, speed)
            self.assertEqual(w.replay_remaining, 0)
            w.presses.put(1)
            self.assertEqual(w.sample_inputs(8001), 2)

    def test_replay_handoff(self):
        w = QtSession(None, io.BytesIO())
        w.start_replay(16)
        with patch.object(w.closed, "wait") as wait:
            self.assertEqual(w.pace(16), 16)
            wait.assert_not_called()
            self.assertEqual(w.pace(17), 1)
            self.assertEqual(w.replay_remaining, 0)

    def test_same_deadline_for_boot_and_input(self):
        for key in (None, 0, 1, 2, 3):
            with self.subTest(key=key):
                w = WindowSession()
                w.realtime_start = 10.0
                if key is not None:
                    w.frame = b"room"
                    w.presses.put(key)
                    self.assertEqual(w.sample_inputs(1), 1 << key)
                with patch("viewer.time.monotonic", side_effect=[10.125, 10.256]), \
                        patch.object(w.closed, "wait") as wait:
                    w.pace(256)
                    wait.assert_called_once()
                    self.assertAlmostEqual(wait.call_args.args[0], .131)
                    self.assertLessEqual(abs(w.clock_ticks - 256), 1)

    def test_camera_preserves_black_frame(self):
        output = io.BytesIO()
        w = QtSession(None, output)
        w.presses.put(3)
        w.sample_inputs(1)
        w.frame = BLANK_FRAME
        self.assertEqual(output.getvalue(), HEADER.pack(b"F", len(BLANK_FRAME)) + BLANK_FRAME)

    def test_hold_and_release(self):
        w = WindowSession()
        w.touch_mask = 4
        self.assertEqual(w.sample_inputs(1), 4)
        self.assertEqual(w.sample_inputs(400), 4)
        w.touch_mask = 0
        self.assertEqual(w.sample_inputs(401), 0)

    def test_idle_sampling_and_pending_swipe(self):
        w = WindowSession()
        self.assertEqual(w.sample_inputs(200), 0)
        w.presses.put(3)
        w.presses.put(1)
        self.assertEqual(w.sample_inputs(201), 10)
        self.assertEqual(w.sample_inputs(281), 8)
        w.queue_swipe(1)
        w.queue_swipe(0)
        self.assertEqual(w.sample_inputs(282), 9)
        self.assertEqual(w.sample_inputs(362), 2)
        self.assertEqual(w.sample_inputs(442), 4)
        self.assertEqual(w.sample_inputs(522), 0)
        self.assertEqual(w.sample_inputs(602), 0)
        w.touch_mask = 5
        self.assertEqual(w.sample_inputs(603), 5)

    def test_camera_ramp_matches_per_pixel(self):
        from camera_image import test_pattern
        for width, height in ((1, 1), (12, 3), (17, 15), (320, 240)):
            expected = bytearray()
            for y in range(height):
                for x in range(width):
                    cross = abs(x - width//2) < 3 or abs(y - height//2) < 3
                    expected.extend((224 if cross else 32 + 160*x//width, 128))
            self.assertEqual(test_pattern(width, height), expected)

    def test_downward_swipe_presses_all_pads_once(self):
        w = WindowSession()
        w.queue_swipe(2)
        self.assertEqual([w.sample_inputs(t) for t in range(1, 641)], [7] * 640)
        self.assertEqual(w.sample_inputs(641), 0)
        self.assertEqual(w.sample_inputs(721), 0)

    def test_swipe_after_short_tap(self):
        w = WindowSession()
        w.presses.put(0)
        self.assertEqual(w.sample_inputs(1), 1)
        w.queue_swipe(0)
        self.assertEqual(w.sample_inputs(82), 4)
        self.assertEqual(w.sample_inputs(162), 2)
        self.assertEqual(w.sample_inputs(242), 1)
        self.assertEqual(w.sample_inputs(322), 0)


if __name__ == "__main__":
    unittest.main()

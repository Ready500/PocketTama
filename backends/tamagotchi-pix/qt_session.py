# SPDX-License-Identifier: GPL-3.0-or-later
"""Local binary pipe between the Qt host and the Pix worker."""

import os
import struct
import sys
import threading
import time
from datetime import datetime

from camera_image import resize_yuyv, test_pattern
from i2c import RTC_TICKS_PER_SECOND
from viewer import BLANK_FRAME, REALTIME_BATCH_TICKS, WindowSession

HEADER = struct.Struct("<cI")
WIDTH, HEIGHT = 320, 240
CAMERA_BYTES = WIDTH * HEIGHT * 2
PACKET_LENGTHS = {b"D": (1,), b"H": (0, 4), b"K": (1,), b"B": (1,), b"S": (1,), b"I": (0, CAMERA_BYTES), b"Q": (0,), b"V": (0,), b"P": (1,), b"L": (1,), b"F": (1,)}


PACKET_LENGTHS[b"Z"] = (0,)
PACKET_LENGTHS[b"W"] = (1,)
PACKET_LENGTHS[b"T"] = (1,)
PACKET_LENGTHS[b"G"] = (1,)
PACKET_LENGTHS[b"J"] = (0,)
PACKET_LENGTHS[b"Y"] = (1,)


def standby_time():
    # Linux monotonic time omits system suspend. Count that interval once.
    if hasattr(time, "CLOCK_BOOTTIME"):
        return time.clock_gettime(time.CLOCK_BOOTTIME)
    return time.monotonic()


class QtSession(WindowSession):
    def care_dispatch(self, ram, party):
        # Only the wake dispatcher consumes the committed event. Timer
        # creation also runs speculatively while predicting the next wake.
        ctx = struct.unpack_from("<I", ram, 8)[0] - 0x30000000
        if not 0 <= ctx <= len(ram) - 10:
            return
        flags, event = struct.unpack_from("<H6xH", ram, ctx)
        if flags & 4 and event in (13, 14):
            self.care_pending |= 1 << (event - 13)
            self.care_flush(ram, party)

    def care_flush(self, ram, party):
        if self.replay_remaining or self.resume_ticks or self.deferred_ticks:
            return
        slots = struct.unpack_from("<4I", ram, 0x2010 if party else 0x1ee4)
        left = [t if 0 < t <= 900 and not flag & 1 else 0
                for t, flag in zip(slots[::2], slots[1::2])]
        mask, self.care_pending = self.care_pending, 0
        if any(t and mask & (1 << i) for i, t in enumerate(left)):
            self.emit(b"N", struct.pack("<HH", *left))

    def __init__(self, input_stream, output_stream):
        self.care_pending = 0
        self.alarm_wake = False
        self.device_sync = False
        self.next_clock_check = 10000
        self.slow_until = 0
        self.sync_lag = 0
        self.alarm_extension = None
        self.input = input_stream
        self.pad_writer = None
        self.output = output_stream
        self.pixels = None
        self.presented_pixels = None
        self.camera_pixels = None
        self.cached_source = None
        self.cached_size = None
        self.cached_frame = None
        self.capturing = False
        self.commands = threading.Condition()
        self.paused = False
        self.parked = False
        self.resume_ticks = 0
        self.deferred_ticks = 0
        self.clock_ready_at = None
        self.keep_lcd = False
        self.sleeping = False
        self.wake_armed = False
        self.consume_shutter = False
        self.save_requested = False
        self.reset_requested = False
        self.replay_remaining = 0
        self.replay_reported = 0
        self.replay_finished = False
        self.speed_fix = True
        self.timing_enabled = False
        self.last_sample = None
        self.timed_output = self.output_blocked = False
        self.interactive_until = 0.0
        self.speed = self.paced_speed = 1
        super().__init__()

    def timing_sample(self, tick, instructions, cpi, hz, interrupts):
        if self.paused or self.parked or self.replay_remaining or self.speed != 1:
            self.last_sample = None
            return
        if self.last_sample is not None and 0 <= tick - self.last_sample < 1000:
            return
        self.last_sample = tick
        self.emit(b"T", struct.pack("<QQQQ", tick, instructions * cpi * 1000000 // hz,
                                    interrupts, int(time.monotonic() * 1000000)))

    def emit(self, kind, payload):
        if self.timed_output and kind in (b"F", b"A"):
            # Timestamp the scan or end of the PCM block in board time.
            payload = struct.pack("<Q", self.clock_ticks) + payload
            kind = kind.lower()
        try:
            self.output.write(HEADER.pack(kind, len(payload)) + payload)
            self.output.flush()
        except (BrokenPipeError, OSError):
            self.closed.set()

    def queue_clock_gap(self, ticks, loaded):
        # Continue can reset the firmware's RTC baseline. Keep the saved
        # calendar until the restored scene commits its first valid save.
        self.deferred_ticks = ticks if loaded else 0
        self.clock_ready_at = None

    def clock_ready(self, tick):
        if self.deferred_ticks and self.clock_ready_at is None:
            # A normal wake writes a boot checkpoint before the loading
            # animation. Its RTC polling loop must finish first. A Continue
            # checkpoint is already in the restored scene.
            self.clock_ready_at = max(9500, tick + 250)

    def apply_clock_gap(self, rtc, tick):
        if (self.clock_ready_at is None or tick < self.clock_ready_at
                or rtc.transfer_active or rtc.registers[0] & 32):
            return
        self.start_replay(self.deferred_ticks)
        self.deferred_ticks = 0
        self.clock_ready_at = None

    def start_replay(self, ticks):
        self.replay_remaining = ticks
        if ticks:
            self.release_inputs()
            self.report_replay()

    def report_replay(self):
        seconds = (self.replay_remaining + RTC_TICKS_PER_SECOND - 1) // RTC_TICKS_PER_SECOND
        if seconds != self.replay_reported:
            self.replay_reported = seconds
            self.emit(b"R", struct.pack("<I", seconds))

    @property
    def touch_mask(self):
        return self._touch_mask

    @touch_mask.setter
    def touch_mask(self, mask):
        self._touch_mask = mask
        if self.pad_writer is not None:
            self.pad_writer(mask)

    def bind_pads(self, writer):
        self.pad_writer = writer
        if writer is not None:
            writer(self.touch_mask)

    def sample_inputs(self, tick):
        if self.replay_remaining:
            return 0
        mask = super().sample_inputs(tick)
        # Live A/B/C levels are sampled directly by the GPIO hook. Only
        # scheduled presses, swipes and the shutter use the tick latch.
        if self.pad_writer is not None:
            return (mask & 8) | self.synthetic_pads
        return mask

    def frame_due(self):
        if self.replay_remaining:
            return False
        # The board clock already paces normal play. Let present() suppress
        # identical pixels without dropping intermediate animation states.
        return True

    def audio(self, pcm):
        if not self.replay_remaining and self.speed == 1:
            self.emit(b"A", pcm)

    @property
    def frame(self):
        return self.pixels

    @frame.setter
    def frame(self, value):
        self.pixels = value
        self.present(value)

    def present(self, pixels):
        if not self.replay_remaining and pixels is not None and pixels != self.presented_pixels:
            self.presented_pixels = pixels
            self.emit(b"F", pixels)

    def publish_ppu_frame(self, pixels):
        # pace() already schedules the board clock. Waiting a second time
        # on late frames also stalls PWM and prevents recovery after a hiccup.
        self.frame = pixels

    def take_clock_ticks(self):
        # The RTC was already advanced by each completed board interval.
        return 0

    def align_clock(self, rtc, tick):
        from i2c import decimal
        self.next_clock_check = tick + 1000
        r = rtc.registers
        if (self.speed != 1 or self.paused or self.parked or self.resume_ticks
                or self.deferred_ticks or self.replay_remaining or rtc.transfer_active
                or rtc.pending or r[0] & 32 or r[2] & 128 or r[7] & 128):
            return
        try:
            local = datetime(2000 + decimal(r[8]), decimal(r[7]), decimal(r[5]),
                             decimal(r[4]), decimal(r[3]), decimal(r[2]), rtc.subseconds * 1000)
        except ValueError:
            return
        gap = int((datetime.now() - local).total_seconds() * 1000)
        self.next_clock_check = tick + 15000
        # Never age a pet by years if its firmware calendar was never set.
        if abs(gap) > 30 * 86400000:
            self.sync_lag = 0
            return
        self.sync_lag = max(0, -gap - 500)
        if gap > 1500:
            self.start_replay(gap)
        elif gap < -1500:
            # Stretch wall pacing only. All board domains run intact.
            self.slow_until = tick + min(15000, (-gap - 500) * 20)

    def pace(self, tick):
        elapsed = tick - self.clock_ticks
        self.clock_ticks = self.emulated_ticks = tick
        if self.replay_remaining:
            # Only the pacing wait is bypassed. All clocks follow board time.
            self.replay_remaining = max(0, self.replay_remaining - elapsed)
            self.report_replay()
            self.replay_finished = not self.replay_remaining
            return elapsed
        speed = self.speed
        if self.device_sync and speed == 1 and tick < self.slow_until and self.realtime_start is not None:
            self.realtime_start += elapsed * 0.00005
        if self.replay_finished or self.realtime_start is None or speed != self.paced_speed:
            self.replay_finished = False
            self.paced_speed = speed
            self.realtime_start = time.monotonic() - (tick - elapsed) / (RTC_TICKS_PER_SECOND * (speed or 1))
        batch = 2 if self.speed_fix and speed == 1 else REALTIME_BATCH_TICKS
        if batch == 2 and time.monotonic() < self.interactive_until:
            batch = 1
        if speed and tick % batch == 0:
            delay = self.realtime_start + tick / (RTC_TICKS_PER_SECOND * speed) - time.monotonic()
            # Keep short scheduler delays inside the two-block audio reserve.
            # A longer stall starts a new epoch instead of a catch-up burst.
            if speed == 1 and delay < -.040:
                self.realtime_start -= delay
                return elapsed
            if (sys.platform == "win32" and sys.version_info >= (3, 11)
                    and 0 < delay <= .002 and speed == 1 and self.speed_fix):
                # Windows Event.wait rounds short timeouts to milliseconds.
                # Keep long waits interruptible and the original clock epoch.
                time.sleep(delay)
            elif delay > 0:
                self.closed.wait(delay)
        return elapsed

    def set_camera_active(self, active):
        if self.capturing != active:
            self.capturing = active
            if not active:
                self.camera_pixels = None
            self.emit(b"C", bytes((active,)))

    def camera_source(self, width, height):
        pixels = self.camera_pixels
        if pixels is None:
            return test_pattern(width, height)
        if self.cached_source is not pixels or self.cached_size != (width, height):
            self.cached_frame = resize_yuyv(pixels, WIDTH, HEIGHT, width, height)
            self.cached_source = pixels
            self.cached_size = (width, height)
        return self.cached_frame

    def reset_board(self):
        with self.commands:
            self.next_clock_check = 10000
            self.slow_until = 0
            if self.reset_requested:
                self.care_pending = 0
            self.reset_requested = False
            # The host can deliver the held shutter after the guest has
            # restarted. Only its release ends the consumed wake press.
            self.sleeping = self.wake_armed = False
            self.replay_finished = False
            self.reset_timing_and_inputs()

    def arm_wake(self):
        # A shutter edge during flash persistence or CPU teardown must survive
        # until the outer run loop can power the board back on.
        with self.commands:
            self.wake_armed = True
            self.sleeping = True
            self.touch_mask = 0

    def standby(self, rtc, save):
        """Queue time spent asleep for execution when the CPU resumes."""
        with self.commands:
            # A rapid round trip through the library can complete while the
            # old CPU is still being torn down, before our first wait.
            alarm = self.wake_armed and (self.alarm_wake or
                     (self.device_sync and self.replay_remaining)) and not self.keep_lcd
            if alarm:
                from pix_alarm import due_ms, sleep_clock
                try:
                    due = due_ms(rtc)
                except ValueError:
                    alarm = False
            if alarm and self.replay_remaining:
                used, fired = sleep_clock(rtc, self.replay_remaining)
                self.replay_remaining -= used
                self.alarm_extension = bytes(rtc.registers[9:])
                if fired:
                    self.sleeping = False
                else:
                    due -= used
                    if not self.alarm_wake:
                        self.sleeping = False
                self.report_replay()
            auto_wake = self.resume_ticks > 0 or (self.wake_armed and self.replay_remaining > 0)
            if not self.wake_armed:
                self.sleeping = True
                self.touch_mask = 0
            self.wake_armed = False
            # Same latch release as the shutter, without injecting a camera
            # key into the newly powered board. Pause and parking still win.
            if auto_wake:
                self.sleeping = False
            if self.keep_lcd or self.replay_remaining or self.closed.is_set() or self.reset_requested:
                self.sleeping = False
                return
            self.present(BLANK_FRAME)
            started = previous = standby_time()
            fraction = 0.0
            save()
            if alarm:
                self.emit(b"J", b"\x01")
            while not self.closed.is_set() and (self.parked or self.paused or self.sleeping):
                paused = self.paused or self.parked
                speed = self.speed or 1
                timeout = due / (1000 * speed) if alarm and self.alarm_wake and not paused and self.sleeping else None
                if timeout and self.device_sync and speed == 1 and self.sync_lag:
                    timeout += min(self.sync_lag / 1000, timeout * 0.05)
                self.commands.wait(timeout)
                now = standby_time()
                if not paused:
                    ticks = fraction + (now - previous) * RTC_TICKS_PER_SECOND * speed
                    if self.device_sync and speed == 1 and self.sync_lag:
                        correction = min(self.sync_lag, ticks / 21)
                        ticks -= correction
                        self.sync_lag -= correction
                    if alarm and due:
                        used, fired = sleep_clock(rtc, int(ticks))
                        ticks -= used
                        due -= used
                        self.alarm_extension = bytes(rtc.registers[9:])
                        if fired:
                            self.sleeping = False
                            alarm = False
                    self.deferred_ticks = min(2592000000, self.deferred_ticks + int(ticks))
                    self.clock_ready_at = self.clock_ticks
                    fraction = ticks % 1
                previous = now
                if self.resume_ticks:
                    self.sleeping = False
                if self.save_requested:
                    self.save_requested = False
                    save()
            if self.alarm_extension is not None or alarm:
                self.emit(b"J", b"\x00")
            if self.realtime_start is not None:
                self.realtime_start += previous - started
            save()

    def service_controls(self, save, rtc=None):
        if not (self.parked or self.resume_ticks or self.paused or self.save_requested or self.output_blocked):
            return

        with self.commands:
            started = time.monotonic()
            while not self.closed.is_set():
                if self.save_requested:
                    self.save_requested = False
                    if save is not None:
                        save()
                if not self.parked and not self.paused and not self.output_blocked:
                    break
                self.commands.wait()
            if self.resume_ticks and not self.closed.is_set():
                ticks = min(2592000000, self.replay_remaining + self.resume_ticks)
                if self.deferred_ticks:
                    self.deferred_ticks = min(2592000000, self.deferred_ticks + ticks)
                else:
                    self.start_replay(ticks)
                self.resume_ticks = 0
            elapsed = time.monotonic() - started
            if self.realtime_start is not None:
                self.realtime_start += elapsed

    def receive(self):
        def read_exact(length):
            data = bytearray()
            while len(data) < length:
                chunk = os.read(self.input.fileno(), length - len(data))
                if not chunk:
                    break
                data.extend(chunk)
            return bytes(data)

        try:
            while not self.closed.is_set():
                header = read_exact(HEADER.size)
                if len(header) != HEADER.size:
                    return
                kind, length = HEADER.unpack(header)
                if length not in PACKET_LENGTHS.get(kind, ()):
                    return
                data = read_exact(length)
                if len(data) != length or kind == b"Q":
                    return
                if kind == b"T":
                    self.last_sample = None
                    self.timing_enabled = bool(data[0])
                    continue
                if kind == b"W":
                    with self.commands:
                        self.timed_output = True
                        self.output_blocked = bool(data[0])
                        self.commands.notify_all()
                    continue
                if kind == b"J":
                    with self.commands:
                        self.commands.notify_all()
                    continue
                if kind == b"Y":
                    self.device_sync = bool(data[0])
                    self.slow_until = 0
                    self.sync_lag = 0
                    continue
                if kind == b"G":
                    with self.commands:
                        if data[0] and not self.alarm_wake and self.sleeping:
                            self.sleeping = False
                        self.alarm_wake = bool(data[0])
                        self.commands.notify_all()
                    continue
                if kind == b"D":
                    self.speed_fix = bool(data[0])
                    continue
                if kind == b"H":
                    # The host owns the application clock. Park without
                    # discarding the CPU, RAM, peripheral or power state.
                    with self.commands:
                        if not data:
                            self.parked = True
                            self.touch_mask = 0
                            self.save_requested = True
                        elif self.parked:
                            self.parked = False
                            if not self.paused:
                                self.resume_ticks += int.from_bytes(data, "little")
                        self.commands.notify()
                    continue
                if self.parked and kind != b"V":
                    continue
                if kind == b"Z":
                    with self.commands:
                        if not (self.paused or self.replay_remaining or self.resume_ticks):
                            self.reset_requested = True
                            self.sleeping = False
                            self.commands.notify()
                    continue
                if kind == b"F":
                    if data[0] in (0, 1, 2, 4, 10, 30, 60):
                        with self.commands:
                            self.speed = data[0]
                            self.commands.notify()
                    continue
                if kind == b"L":
                    with self.commands:
                        self.keep_lcd = bool(data[0])
                        if self.keep_lcd:
                            self.sleeping = False
                            self.commands.notify()
                    continue
                if (self.replay_remaining or self.resume_ticks) and kind != b"V":
                    continue
                if kind in (b"K", b"B", b"S"):
                    self.interactive_until = time.monotonic() + 0.35
                    with self.commands:
                        if kind == b"K" and self.consume_shutter:
                            self.consume_shutter = bool(data[0] & 8)
                            data = bytes([data[0] & 7])
                        if self.sleeping:
                            if not self.paused and ((kind == b"K" and data[0] & 8)
                                                    or (kind == b"B" and data[0] == 3)):
                                # Qt sends a tap followed by the held keyboard mask.
                                # Swallow the entire wake press through key release.
                                self.consume_shutter = True
                                self.sleeping = False
                                self.commands.notify()
                            continue
                if kind in (b"P", b"V"):
                    with self.commands:
                        if kind == b"P":
                            self.paused = bool(data[0])
                        else:
                            self.save_requested = True
                        self.commands.notify()
                elif kind == b"I":
                    self.camera_pixels = data or None
                elif kind == b"K":
                    self.touch_mask = data[0] & 15
                elif kind == b"B" and data[0] < len(self.press_until):
                    self.presses.put(data[0])
                elif kind == b"S":
                    self.queue_swipe(data[0])
        except OSError:
            pass
        finally:
            with self.commands:
                self.closed.set()
                self.commands.notify()


def run_qt(run, output):
    if sys.platform == "win32":
        import msvcrt
        msvcrt.setmode(sys.stdin.fileno(), os.O_BINARY)
    session = QtSession(sys.stdin.buffer, output)
    threading.Thread(target=session.receive, daemon=True).start()
    try:
        return run(session)
    finally:
        session.set_camera_active(False)
        session.closed.set()

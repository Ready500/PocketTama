# SPDX-License-Identifier: GPL-3.0-or-later
"""Render the Pix chime timer's PWM output into PCM samples."""

import sys
from array import array
from functools import lru_cache

from i2c import RTC_TICKS_PER_SECOND


PWM_BASE = 0x40006000
PWM_COMPARE = PWM_BASE + 0x1c
PWM_PERIOD = PWM_BASE + 0x24
PWM_OUTPUT = PWM_BASE + 0x34
TIMER_CLOCK_HZ = 12_000_000
SAMPLE_RATE = 24_000
SAMPLES_PER_TICK = SAMPLE_RATE // RTC_TICKS_PER_SECOND
BLOCK_TICKS = 20
EDGE_SAMPLES = SAMPLE_RATE * 2 // 1000
# Output calibration only. The PWM duty cycle and timer remain unchanged.
# 1,052 RMS at 4,000 in the setup sequence gives ~5,520 at 21,000.
# Both the bias and the duty contribution stay within [0, PWM_AMPLITUDE].
PWM_AMPLITUDE = 21_000


SILENT_TICK = array("h", [0]) * SAMPLES_PER_TICK


@lru_cache(maxsize=256)
def pwm_tick(period, compare, phase):
    cycle = period * SAMPLE_RATE
    threshold = compare * SAMPLE_RATE
    cycles, remainder = divmod(TIMER_CLOCK_HZ, cycle)
    low_time_per_sample = cycles * threshold
    bias = PWM_AMPLITUDE * compare // period
    samples = array("h")
    for _ in range(SAMPLES_PER_TICK):
        end = phase + remainder
        low_time = low_time_per_sample + max(0, min(end, threshold) - phase)
        if end >= cycle:
            end -= cycle
            low_time += min(end, threshold)
        phase = end
        samples.append(bias - PWM_AMPLITUDE * low_time // TIMER_CLOCK_HZ)
    return phase, samples


class PwmAudio:
    def __init__(self, cpu, write_hook, sink):
        self.control = self.period = self.compare = self.phase = self.output = 0
        self.gain = 0
        self.tail = None
        self.history = (0, 0, 0, 0)
        self.buffer = array("h")
        self.sink = sink
        for register in (PWM_BASE, PWM_COMPARE, PWM_PERIOD, PWM_OUTPUT):
            cpu.hook_add(write_hook, self.write, begin=register, end=register + 3)

    def write(self, _cpu, _access, address, size, value, _data):
        if size != 4:
            return
        if address == PWM_BASE:
            if not self.control & 1 and value & 1:
                self.phase = 0
            self.control = value
        elif address == PWM_COMPARE:
            self.compare = value
        elif address == PWM_PERIOD:
            self.period = value
            self.phase = 0
        elif address == PWM_OUTPUT:
            self.output = value

    def tick(self):
        if self.control & 1 and self.output & 2 and 0 < self.compare < self.period:
            self.phase, samples = pwm_tick(self.period, self.compare, self.phase)
            self.tail = self.period, self.compare, self.phase
            if self.gain == EDGE_SAMPLES:
                self.buffer.extend(samples)
            else:
                for sample in samples:
                    self.gain = min(self.gain + 1, EDGE_SAMPLES)
                    self.buffer.append(sample * self.gain // EDGE_SAMPLES)
        elif self.gain:
            # Continue the outgoing wave independently of timer resets or retuning.
            period, compare, phase = self.tail
            phase, samples = pwm_tick(period, compare, phase)
            self.tail = period, compare, phase
            for sample in samples:
                self.gain = max(0, self.gain - 1)
                self.buffer.append(sample * self.gain // EDGE_SAMPLES)
        else:
            self.buffer.extend(SILENT_TICK)
        if len(self.buffer) >= SAMPLES_PER_TICK * BLOCK_TICKS:
            self.flush()

    def flush(self):
        if self.buffer:
            # Output-only binomial FIR at 24 kHz. Keep four inputs across packets.
            if any(self.history) or any(self.buffer):
                a, b, c, d = self.history
                for i, x in enumerate(self.buffer):
                    self.buffer[i] = (a + 4*(b+d) + 6*c + x + 8) >> 4
                    a, b, c, d = b, c, d, x
                self.history = a, b, c, d
            if sys.byteorder != "little":
                self.buffer.byteswap()
            self.sink(self.buffer.tobytes())
            self.buffer = array("h")

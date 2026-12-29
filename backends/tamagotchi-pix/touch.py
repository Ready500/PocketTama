# SPDX-License-Identifier: GPL-3.0-or-later
"""Scheduled touch input for the Pix GPIO-backed touch channels."""

import argparse


TOUCH_PORT = 0x4001a000
TOUCH_MASK = 0x07
SHUTTER_INPUT = 0x08
SHUTTER_STATUS = 0x45000300
SHUTTER_RELEASED = 0x8000


def parse_tap(spec):
    """Parse BUTTON@TICK:DURATION, with times in dispatched SysTicks."""
    try:
        button, timing = spec.upper().split("@", 1)
        start, duration = map(int, timing.split(":", 1))
        pin = {"A": 0, "B": 1, "C": 2, "S": 3}[button]
        if start < 0 or duration < 1:
            raise ValueError
    except (ValueError, KeyError) as error:
        raise argparse.ArgumentTypeError("tap must be A, B, C or S followed by @TICK:DURATION") from error
    return start, start + duration, 1 << pin


class TouchInput:
    def __init__(self, taps):
        self.taps = taps
        self.active = 0
        self.active_reads = 0

    def tick(self, tick, live_mask=0):
        self.active = live_mask
        for start, end, mask in self.taps:
            if start <= tick < end:
                self.active |= mask

    def read_bit(self, address, mask, gpio_value):
        if address == TOUCH_PORT and mask & TOUCH_MASK:
            pressed = bool(self.active & mask)
            self.active_reads += pressed
            return pressed
        return bool(gpio_value & mask)

    def shutter_status(self, idle_status):
        if self.active & SHUTTER_INPUT:
            return idle_status & ~SHUTTER_RELEASED
        return idle_status

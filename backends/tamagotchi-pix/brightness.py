# SPDX-License-Identifier: GPL-3.0-or-later
"""Rectangular PPU brightness transitions."""

import struct
from functools import lru_cache

from graphics import GRAPHICS_REGISTERS
from lcd import PANEL_HEIGHT, PANEL_WIDTH


@lru_cache(maxsize=16384)
def adjust(pixel, level, decrease):
    scale = 16 - level
    red = (((pixel >> 11) & 31) * scale + (0 if decrease else 31 * level)) // 16
    green = (((pixel >> 5) & 63) * scale + (0 if decrease else 63 * level)) // 16
    blue = ((pixel & 31) * scale + (0 if decrease else 31 * level)) // 16
    return red << 11 | green << 5 | blue


def apply_brightness(cpu, frame, native=None):
    control, left, top, right, bottom = struct.unpack(
        "<5I", cpu.mem_read(GRAPHICS_REGISTERS + 0x74, 20)
    )
    level = min(control & 0x1f, 16)
    if not control & 0x80 or not level:
        return frame
    if native is not None:
        return native(frame, control, left, top, right, bottom)

    decrease = bool(control & 0x20)
    outside = bool(control & 0x40)
    left, top = min(left, PANEL_WIDTH), min(top, PANEL_HEIGHT)
    right, bottom = min(right, PANEL_WIDTH), min(bottom, PANEL_HEIGHT)
    if left >= right or top >= bottom:
        if outside:
            return [adjust(pixel, level, decrease) for pixel in frame]
        return frame

    pixels = frame.copy()
    for row in range(PANEL_HEIGHT):
        if top <= row < bottom:
            spans = ((0, left), (right, PANEL_WIDTH)) if outside else ((left, right),)
        else:
            spans = ((0, PANEL_WIDTH),) if outside else ()
        for start, end in spans:
            start += row * PANEL_WIDTH
            end += row * PANEL_WIDTH
            pixels[start:end] = [adjust(pixel, level, decrease) for pixel in frame[start:end]]
    return pixels

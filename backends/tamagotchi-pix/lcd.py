# SPDX-License-Identifier: GPL-3.0-or-later
"""Pixel ingress and address mapping for the Pix's LCD command interface."""

import struct
import zlib
from functools import lru_cache

from graphics import GRAPHICS_REGISTERS, LCD_CONTROL


LCD_DATA = GRAPHICS_REGISTERS + 0xc8
PANEL_WIDTH = 128
PANEL_HEIGHT = 128
COLUMN_OFFSET = 2
ROW_OFFSET = 1
MADCTL_BGR = 0x08
MADCTL_SWAP_AXES = 0x20
MADCTL_MIRROR_X = 0x40
MADCTL_MIRROR_Y = 0x80


@lru_cache(maxsize=4096)
def rgb888(value, bgr=False):
    return expand_rgb565(value, bgr)


def expand_rgb565(value, bgr):
    red, green, blue = (value >> 11) & 31, (value >> 5) & 63, value & 31
    if bgr:
        red, blue = blue, red
    return bytes(((red << 3) | (red >> 2),
                  (green << 2) | (green >> 4),
                  (blue << 3) | (blue >> 2)))


@lru_cache(maxsize=2)
def frame_rgb_table(bgr):
    return tuple(expand_rgb565(value, bgr) for value in range(65536))


def frame_rgb888(pixels, bgr):
    return b"".join(map(frame_rgb_table(bgr).__getitem__, pixels))


def save_rgb_png(path, pixels):
    def chunk(name, data):
        return (struct.pack(">I", len(data)) + name + data
                + struct.pack(">I", zlib.crc32(name + data)))

    stride = PANEL_WIDTH * 3
    rows = b"".join(b"\0" + pixels[i:i + stride]
                    for i in range(0, len(pixels), stride))
    header = struct.pack(">IIBBBBB", PANEL_WIDTH, PANEL_HEIGHT, 8, 2, 0, 0, 0)
    with path.open("xb") as file:
        file.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                   + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class ColorLcd:
    def __init__(self):
        self.pending_scanout = None
        self.next_scan = None
        self.configure_scan(5, 58, 58)
        self.rgb = bytearray(PANEL_WIDTH * PANEL_HEIGHT * 3)
        self.pixels_written = 0
        self.unwritten_pixels = set(range(PANEL_WIDTH * PANEL_HEIGHT))
        self.display_on = False
        self.sleeping = True
        self.pixel_mode = 0
        self.bgr = False
        self.orientation = 0
        self.column = (COLUMN_OFFSET, COLUMN_OFFSET + PANEL_WIDTH - 1)
        self.row = (ROW_OFFSET, ROW_OFFSET + PANEL_HEIGHT - 1)
        self.x, self.y = self.column[0], self.row[0]
        self.current = None
        self.params = bytearray()

    def transfer(self, mode, value):
        if mode == 5:
            self.command(value & 0xff)
        elif mode == 7:
            self.data_byte(value & 0xff)
        elif mode == 0x0f and self.current in (0x2c, 0x3c) and self.pixel_mode == 5:
            self.params.clear()
            self.write_pixel(value & 0xffff)

    @property
    def initialized(self):
        return not self.unwritten_pixels

    def frame(self):
        if self.pixels_written and self.display_on and not self.sleeping:
            return bytes(self.rgb)

    def configure_scan(self, rate, front, back):
        # ST7735S-compatible FRMCTR1 model. Assume 128 driven rows and
        # nominal oscillator. Keep deadlines in oscillator cycles.
        self.scan_cycles = (40 + 2 * (rate & 15)) * (
            PANEL_HEIGHT + (front & 63) + (back & 63) + 2)
        self.next_scan = None

    def scan_due(self, board_ms):
        if self.sleeping or not self.display_on:
            self.next_scan = self.pending_scanout = None
            return False
        now = board_ms * 850
        if self.next_scan is None:
            self.next_scan = now + self.scan_cycles
        if now < self.next_scan:
            return False
        self.next_scan += (1 + (now - self.next_scan) // self.scan_cycles) * self.scan_cycles
        return True

    def command(self, value):
        self.current = value
        self.params.clear()
        if value == 0x10:
            self.sleeping = True
            self.next_scan = self.pending_scanout = None
        elif value == 0x11:
            self.sleeping = False
        elif value == 0x28:
            self.display_on = False
            self.next_scan = self.pending_scanout = None
        elif value == 0x29:
            self.display_on = True
        elif value == 0x2c:
            self.x, self.y = self.column[0], self.row[0]

    def data_byte(self, value):
        if self.current == 0xb1:
            self.params.append(value)
            if len(self.params) == 3:
                self.configure_scan(*self.params)
                self.current = None
        elif self.current in (0x2a, 0x2b):
            self.params.append(value)
            if len(self.params) == 4:
                start, end = struct.unpack(">HH", self.params)
                if self.current == 0x2a:
                    self.column = (start, end)
                else:
                    self.row = (start, end)
                self.current = None
        elif self.current == 0x36:
            self.bgr = bool(value & MADCTL_BGR)
            self.orientation = value & (MADCTL_SWAP_AXES | MADCTL_MIRROR_X | MADCTL_MIRROR_Y)
            self.current = None
        elif self.current == 0x3a:
            self.pixel_mode = value & 7
            self.current = None
        elif self.current in (0x2c, 0x3c):
            self.params.append(value)
            if self.pixel_mode == 5 and len(self.params) == 2:
                self.write_pixel(int.from_bytes(self.params, "big"))
                self.params.clear()
            elif self.pixel_mode == 6 and len(self.params) == 3:
                rgb = bytes((channel & 0xfc) | (channel >> 6) for channel in self.params)
                self.write_rgb(rgb[::-1] if self.bgr else rgb)
                self.params.clear()
            elif self.pixel_mode not in (5, 6):
                self.params.clear()

    def write_pixel(self, value):
        self.write_rgb(rgb888(value, self.bgr))

    def write_rgb(self, rgb):
        if self.column[1] < self.column[0] or self.row[1] < self.row[0]:
            return
        x, y = self.x, self.y
        if self.orientation & MADCTL_SWAP_AXES:
            x, y = y, x
        x, y = x - COLUMN_OFFSET, y - ROW_OFFSET
        if self.orientation & MADCTL_MIRROR_X:
            x = PANEL_WIDTH - 1 - x
        if self.orientation & MADCTL_MIRROR_Y:
            y = PANEL_HEIGHT - 1 - y
        if 0 <= x < PANEL_WIDTH and 0 <= y < PANEL_HEIGHT:
            offset = (y * PANEL_WIDTH + x) * 3
            if self.unwritten_pixels:
                self.unwritten_pixels.discard(offset // 3)
            self.rgb[offset:offset + 3] = rgb
            self.pixels_written += 1
        if self.x < self.column[1]:
            self.x += 1
        else:
            self.x = self.column[0]
            self.y = self.y + 1 if self.y < self.row[1] else self.row[0]

    def save_png(self, path):
        frame = self.frame()
        if frame is None:
            return False

        save_rgb_png(path, frame)
        return True

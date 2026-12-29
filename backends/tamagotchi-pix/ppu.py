# SPDX-License-Identifier: GPL-3.0-or-later
"""Sonix PPU backgrounds and sprite composition for the Pix panel."""

import struct
from functools import lru_cache

from camera import image_ram
from graphics import DISPLAY_TICK_INTERVAL, GRAPHICS_RAM, GRAPHICS_RAM_END, GRAPHICS_REGISTERS
from lcd import PANEL_HEIGHT, PANEL_WIDTH
from sprites import (COLOR_DEPTHS, SPRITE_COUNT, SPRITE_ENABLE, SPRITE_PALETTE, SPRITE_TABLE,
                     decode_rows, signed_coordinate)


TEXT_ENABLE = (1, 2)
TEXT3_ENABLE = 8
PPU_ENABLE = 16
TEXT_BITMAP = 1
TEXT_REGISTER_ATTRIBUTES = 2
TEXT_WALLPAPER = 4
TEXT_RGB565 = 8
TEXT_VERTICAL_SCALE = 0x40
TEXT_BLEND = 0x80
SPRITE_SIZE_EXTENSIONS = (1, 2, 8, 4)
TEXT_TRANSFER = GRAPHICS_REGISTERS + 0x100
SPRITE_AFFINE_TABLE = 0x40057000
FRAME_SIZE = PANEL_WIDTH * PANEL_HEIGHT


def ram_read(cpu, address, length):
    if image_ram(address, length) or GRAPHICS_RAM <= address <= GRAPHICS_RAM_END - length:
        return bytes(cpu.mem_read(address, length))
    return b""


def table_address(pointer):
    # Number and attribute pointers address halfwords relative to the PPU VRAM base.
    return GRAPHICS_RAM + (pointer - GRAPHICS_RAM) * 2


def signed(value, bits):
    value &= (1 << bits) - 1
    sign = 1 << (bits - 1)
    return (value ^ sign) - sign


def blend(top, bottom, level, inverse):
    # Red and blue are far enough apart to multiply without a carry
    # crossing between the two 5-bit channels.
    red_blue = (top & 0xf81f) * level + (bottom & 0xf81f) * inverse
    green = (top & 0x07e0) * level + (bottom & 0x07e0) * inverse
    return ((red_blue >> 4) & 0xf81f) | ((green >> 4) & 0x07e0)

class NativeComposition:
    def __init__(self, base, alpha, compose):
        self.base, self.alpha, self.compose = base, alpha, compose
        self.runs = bytearray()

    def span(self, offset, pixels, blended, sprite=False):
        n = len(pixels)
        flags = n | (0x4000 if blended else 0) | (0x8000 if sprite else 0)
        self.runs.extend(struct.pack(f"<{n+2}H", offset, flags, *pixels))

    @property
    def pixels(self):
        return self.compose(self.base, self.alpha, bytes(self.runs))


class Composition:
    def __init__(self, base, alpha):
        self.pixels = base
        self.alpha = alpha
        self.inverse = 16 - alpha
        self.raw = base.copy() if alpha < 16 else None
        self.sprite = bytearray(FRAME_SIZE) if alpha < 16 else None

    def span(self, offset, pixels, blended, sprite=False):
        end = offset + len(pixels)
        if blended and self.raw is not None:
            previous = self.raw[offset:end]
            blocked = self.sprite[offset:end] if sprite else bytes(len(pixels))
            self.pixels[offset:end] = [
                top if same_kind else blend(top, bottom, self.alpha, self.inverse)
                for top, bottom, same_kind in zip(pixels, previous, blocked)
            ]
        else:
            self.pixels[offset:end] = pixels
        if self.raw is not None:
            self.raw[offset:end] = pixels
            self.sprite[offset:end] = bytes((sprite,)) * len(pixels)


def paint_row(target, runs, x, y, width, flip, blended, sprite=False):
    for start, end, pixels in runs:
        if flip:
            start, end = width - end, width - start
            pixels = pixels[::-1]
        left, right = x + start, x + end
        if 0 <= left and right <= PANEL_WIDTH:
            target.span(y * PANEL_WIDTH + left, pixels, blended, sprite)
        elif left < PANEL_WIDTH and right > 0:
            first, last = max(0, left), min(PANEL_WIDTH, right)
            target.span(y * PANEL_WIDTH + first, pixels[first - left:last - left],
                        blended, sprite)


@lru_cache(maxsize=256)
def rgb565_runs(data, swap_red_blue=False):
    row = struct.unpack(f"<{len(data) // 2}H", data)
    if not swap_red_blue and 0xffff not in row:
        return ((0, len(row), row),) if row else ()
    runs = []
    start = 0
    pixels = []
    for x, pixel in enumerate(row):
        if pixel == 0xffff:
            if pixels:
                runs.append((start, x, tuple(pixels)))
                pixels.clear()
        else:
            if not pixels:
                start = x
            if swap_red_blue:
                pixel = ((pixel & 31) << 11) | (pixel & 0x07e0) | (pixel >> 11)
            pixels.append(pixel)
    if pixels:
        runs.append((start, len(data) // 2, tuple(pixels)))
    return tuple(runs)


def palette_bank(palette, bank, depth, sprite=False):
    colors = 1 << depth
    stride = max(colors, 16)
    start = 0 if not sprite and depth == 8 else bank * stride * 2
    return bytes(palette[start:start + colors * 2])


class TextLayer:
    def __init__(self, cpu, regs, index, swap_bitmap_channels=False):
        self.cpu = cpu
        self.swap_bitmap_channels = swap_bitmap_channels
        first = 1 + index * 9
        (self.scroll_x, self.scroll_y, self.attributes, self.control, numbers, attributes,
         self.display, low, high) = regs[first:first + 9]
        self.display |= regs[0x38 + index] << 30
        self.depth = (self.attributes >> 12) & 3
        self.numbers = table_address(numbers)
        self.attributes_table = table_address(attributes)
        self.pattern = (high & 0xffff) << 16 | (low & 0xffff)
        self.line_bank = (regs[0x24] >> (16 * index)) & 0xff
        self.bits = 16 if self.control & TEXT_RGB565 else COLOR_DEPTHS.get(self.attributes & 3)
        bank = (regs[0] >> (5 + index)) & 1
        self.palette_address = 0x40054000 + 0x200 * index + 0x400 * bank
        self.scale = regs[0x22] & 7 if self.control & TEXT_VERTICAL_SCALE else 0
        self.y_offset = signed(regs[0x23], 11) // 2 if self.scale in (1, 2, 3) else 0

    def draw(self, target):
        screen_size = (self.control >> 8) & 3
        if screen_size == 3 or self.bits is None:
            return
        virtual_width, virtual_height = 512 << screen_size, 256 << screen_size
        palette = ram_read(self.cpu, self.palette_address, 512) if self.bits < 16 else b""
        bitmap = bool(self.control & TEXT_BITMAP)
        tile_width = 8 << ((self.attributes >> 4) & 3)
        tile_height = 8 << ((self.attributes >> 6) & 3)
        stride = virtual_width // tile_width
        wallpaper = bool(self.control & TEXT_WALLPAPER)
        register_attributes = bool(self.control & TEXT_REGISTER_ATTRIBUTES)
        blended = bool(self.control & TEXT_BLEND)
        scroll_x = self.scroll_x % virtual_width
        tile_bytes = tile_width * tile_height * self.bits // 8
        # Several scanlines reuse the same cells and pattern data in this frame.
        cells = {}
        tiles = {}

        bitmap_rows = []
        for y in range(PANEL_HEIGHT):
            # Each mask bit covers eight display lines. The Pix leaves the
            # primary mask clear, and displays the full low-resolution frame.
            if self.display & 0x3fffffff and not self.display & (1 << (y // 8)):
                continue
            source_y = y - self.y_offset
            if self.scale:
                source_y = source_y // 2 if self.scale >= 4 else source_y * (self.scale + 1)
            source_y = (source_y + self.scroll_y) % virtual_height
            if bitmap:
                bitmap_rows.append((y, 0 if wallpaper else source_y))
                continue

            cell_y, row = divmod(source_y, tile_height)
            if self.attributes & 8:
                row = tile_height - 1 - row
            for x in range(-(scroll_x % tile_width), PANEL_WIDTH, tile_width):
                cell_x = (x + scroll_x) // tile_width % stride
                cell = 0 if wallpaper else cell_y * stride + cell_x
                if cell not in cells:
                    number = ram_read(self.cpu, self.numbers + cell * 2, 2)
                    if not number:
                        cells[cell] = (b"", 0, False)
                    else:
                        tile = int.from_bytes(number, "little")
                        if tile not in tiles:
                            tiles[tile] = ram_read(
                                self.cpu, self.pattern + tile * tile_bytes, tile_bytes
                            )
                        attributes = b"" if register_attributes else ram_read(
                            self.cpu, self.attributes_table + cell, 1
                        )
                        bank = attributes[0] & 15 if attributes else (self.attributes >> 8) & 15
                        tile_blend = bool(attributes[0] & 0x40) if attributes else blended
                        cells[cell] = (tiles[tile], bank, tile_blend)
                data, bank, tile_blend = cells[cell]
                if not data:
                    continue
                if self.bits == 16:
                    start = row * tile_width * 2
                    runs = rgb565_runs(data[start:start + tile_width * 2])
                else:
                    colors = palette_bank(palette, bank, self.bits)
                    runs = decode_rows(data, colors, tile_width, tile_height, self.bits, False)[row]
                paint_row(target, runs, x, y, tile_width, self.attributes & 4, tile_blend)

        if bitmap_rows:
            first = min(row for _, row in bitmap_rows)
            last = max(row for _, row in bitmap_rows)
            lows = ram_read(self.cpu, self.numbers + first * 2, (last - first + 1) * 2)
            highs = ram_read(self.cpu, self.attributes_table + first, last - first + 1)
            for y, row in bitmap_rows:
                offset = row - first
                if lows and highs:
                    low = lows[2 * offset:2 * offset + 2]
                    high = highs[offset]
                else:
                    # Preserve individually mapped rows when a table crosses a RAM boundary.
                    low = ram_read(self.cpu, self.numbers + row * 2, 2)
                    high_byte = ram_read(self.cpu, self.attributes_table + row, 1)
                    if not low or not high_byte:
                        continue
                    high = high_byte[0]
                # The boot bitmap at 0x30100080 uses bit 20 of the row address.
                address = (self.line_bank << 24) | (high << 16) | int.from_bytes(low, "little")
                self.draw_bitmap(target, palette, address, scroll_x, y, blended)

    def draw_bitmap(self, target, palette, address, scroll_x, y, blended):
        skip, shift = divmod(scroll_x * self.bits, 8)
        width = PANEL_WIDTH + shift // self.bits
        length = (width * self.bits + 7) // 8
        data = ram_read(self.cpu, address + skip, length)
        if not data:
            return
        if self.bits == 16:
            runs = rgb565_runs(data, self.swap_bitmap_channels)
        else:
            colors = palette_bank(palette, (self.attributes >> 8) & 15, self.bits)
            padded_width = length * 8 // self.bits
            runs = decode_rows(data, colors, padded_width, 1, self.bits, False)[0]
        paint_row(target, runs, -(shift // self.bits), y, width, False, blended)


class Text3Scanout:
    """Latch the alternating RGB565 slices before the guest refills them."""

    def __init__(self, cpu, write_hook):
        self.cpu = cpu
        self.enabled = False
        self.frame_start = None
        self.rows = []
        self.frame = None
        cpu.hook_add(write_hook, self.write_control,
                     begin=GRAPHICS_REGISTERS, end=GRAPHICS_REGISTERS)

    def write_control(self, _cpu, _access, _address, _size, value, _data):
        mask = PPU_ENABLE | TEXT3_ENABLE
        enabled = value & mask == mask
        if enabled != self.enabled:
            self.enabled = enabled
            self.frame_start = None
            self.rows = []
            self.frame = None

    def tick(self, tick):
        if not self.enabled:
            return False
        control, first, second, height, width = struct.unpack(
            "<5I", self.cpu.mem_read(TEXT_TRANSFER, 20))
        if not control & 1 or not (1 <= width <= 1280 and 1 <= height <= 720):
            self.frame_start = None
            self.rows = []
            self.frame = None
            return False
        if self.frame_start is None:
            self.frame_start = tick - 1
        height = min(PANEL_HEIGHT, height)
        slice_height = 16 if self.cpu.mem_read(GRAPHICS_REGISTERS + 0xf0, 1)[0] & 1 else 8
        slice_count = (height + slice_height - 1) // slice_height
        elapsed = tick - self.frame_start
        if len(self.rows) >= height or len(self.rows) // slice_height >= elapsed * slice_count // DISPLAY_TICK_INTERVAL:
            return False
        start = (first, second)[(len(self.rows) // slice_height) % 2]
        for line in range(min(slice_height, height - len(self.rows))):
            self.rows.append(ram_read(self.cpu, start + line * width * 2, min(width, PANEL_WIDTH) * 2))
        if len(self.rows) == height:
            self.frame = self.rows
            self.rows = []
            self.frame_start += DISPLAY_TICK_INTERVAL
        return True


def draw_sprite(cpu, target, source_base, palette, descriptor):
    tile, x_word, y_word, attributes = descriptor
    bits = COLOR_DEPTHS.get(attributes & 3)
    width = 8 << ((y_word >> 10) & 7)
    height = 8 << ((y_word >> 13) & 7)
    if bits is None or max(width, height) > 256:
        return
    affine = attributes & 0x80
    extension = SPRITE_SIZE_EXTENSIONS[(attributes >> 4) & 3] if affine else 1
    draw_width, draw_height = width * extension, height * extension
    x = PANEL_WIDTH // 2 + signed_coordinate(x_word) - draw_width // 2
    y = PANEL_HEIGHT // 2 - signed_coordinate(y_word) - draw_height // 2
    if x >= PANEL_WIDTH or y >= PANEL_HEIGHT or x + draw_width <= 0 or y + draw_height <= 0:
        return
    size = width * height * bits // 8
    data = ram_read(cpu, source_base + tile * size, size)
    if not data:
        return
    colors = palette_bank(palette, (attributes >> 8) & 15, bits, sprite=True)
    if affine:
        matrix_address = SPRITE_AFFINE_TABLE + (x_word >> 10) * 16
        matrix = struct.unpack("<4h2i", cpu.mem_read(matrix_address, 16))
    if isinstance(target, NativeComposition) and hasattr(target.compose, "sprite_runs"):
        extra = (matrix, extension) if affine else ()
        runs = target.compose.sprite_runs(data, colors, x, y, width, height, bits, attributes, *extra)
        if runs is not None:
            target.runs.extend(runs)
            return
    rows = decode_rows(data, colors, width, height, bits)
    blended = bool(attributes & 0x4000)
    if not affine:
        for dy in range(max(0, -y), min(height, PANEL_HEIGHT - y)):
            source_y = height - 1 - dy if attributes & 8 else dy
            paint_row(target, rows[source_y], x, y + dy, width, attributes & 4, blended, True)
        return

    a, b, c, d, x_ref, y_ref = matrix
    texture = [None] * (width * height)
    for row, runs in enumerate(rows):
        offset = row * width
        for start, end, pixels in runs:
            texture[offset + start:offset + end] = pixels
    start_x, end_x = max(0, -x), min(draw_width, PANEL_WIDTH - x)
    if attributes & 4:
        x_ref = width * 256 - 1 - x_ref
        a, b = -a, -b
    if attributes & 8:
        y_ref = height * 256 - 1 - y_ref
        c, d = -c, -d
    for dy in range(max(0, -y), min(draw_height, PANEL_HEIGHT - y)):
        sx_fixed = x_ref + a * start_x + b * dy
        sy_fixed = y_ref + c * start_x + d * dy
        offset = (y + dy) * PANEL_WIDTH + x
        run = []
        for dx in range(start_x, end_x):
            sx, sy = sx_fixed >> 8, sy_fixed >> 8
            sx_fixed += a
            sy_fixed += c
            pixel = texture[sy * width + sx] if 0 <= sx < width and 0 <= sy < height else None
            if pixel is not None:
                run.append(pixel)
            elif run:
                target.span(offset + dx - len(run), run, blended, True)
                run.clear()
        if run:
            target.span(offset + end_x - len(run), run, blended, True)

class PpuFrameCache:
    """Reuse a scanout while every byte used by its compositor still matches."""

    def __init__(self, cpu, external=None, vram=None, validator=None, compositor=None):
        self.cpu = cpu
        self.external = external
        self.vram = vram
        self.reads = {}
        self.validator = validator
        self.compositor = compositor
        self.matches = None
        self.frame = None
        self.text3_frame = None
        self.swap_bitmap_channels = False

    def snapshot(self, address, size):
        # ctypes array slices are byte copies. Never retain a live view as
        # the previous frame, and always leave register reads to the CPU.
        if self.external is not None and 0x30000000 <= address <= 0x30800000 - size:
            offset = address - 0x30000000
            return self.external[offset:offset + size]
        if self.vram is not None and GRAPHICS_RAM <= address <= GRAPHICS_RAM_END - size:
            offset = address - GRAPHICS_RAM
            return self.vram[offset:offset + size]
        return self.cpu.mem_read(address, size)

    def mem_read(self, address, size):
        key = address, size
        if key not in self.reads:
            self.matches = None
            self.reads[key] = self.snapshot(address, size)
        return self.reads[key]

    def unchanged(self, text3_frame, swap_bitmap_channels):
        if (self.reads and self.text3_frame == text3_frame
                and self.swap_bitmap_channels == swap_bitmap_channels):
            if self.validator is not None:
                if self.matches is None:
                    self.matches = self.validator(self.reads, ((0x30000000, self.external),
                                                              (GRAPHICS_RAM, self.vram)))
                return self.matches(self.snapshot)
            return all(self.snapshot(*key) == data for key, data in self.reads.items())
        return False

    def render(self, text3_frame, swap_bitmap_channels, *, invalidated=False):
        if not invalidated and self.unchanged(text3_frame, swap_bitmap_channels):
            return self.frame
        self.matches = None
        self.reads.clear()
        self.frame = ppu_pixels(self, text3_frame, swap_bitmap_channels)
        self.text3_frame = text3_frame
        self.swap_bitmap_channels = swap_bitmap_channels
        return self.frame


def ppu_pixels(cpu, text3_frame=None, swap_bitmap_channels=False):
    """Composite the PPU layers into the panel's RGB565 raster."""
    regs = struct.unpack("<61I", cpu.mem_read(GRAPHICS_REGISTERS, 0xf4))
    control = regs[0]
    if not control & PPU_ENABLE:
        return None
    levels = [[] for _ in range(4)]
    needs_blending = bool(control & 3 and not control & TEXT3_ENABLE)
    if not control & TEXT3_ENABLE:
        for index, enable in enumerate(TEXT_ENABLE):
            if control & enable:
                layer = TextLayer(cpu, regs, index, swap_bitmap_channels)
                levels[layer.depth].append(layer)
    sprites = [[] for _ in range(4)]
    compose = getattr(cpu, "compositor", None)
    if control & SPRITE_ENABLE:
        low, high = regs[0x13:0x15]
        segment = (high & 0xffff) << 16 | (low & 0xffff)
        palette = cpu.mem_read(SPRITE_PALETTE, 8192)
        descriptors = cpu.mem_read(SPRITE_TABLE, SPRITE_COUNT * 8)
        if hasattr(compose, "active_sprites"):
            descriptors = compose.active_sprites(descriptors)
        for descriptor in struct.iter_unpack("<4H", descriptors):
            attributes = descriptor[3]
            if attributes & 0x8000:
                sprites[(attributes >> 12) & 3].append(descriptor)
                needs_blending |= bool(attributes & 0x4000)

    alpha = min(16, regs[0x1b] & 31) if needs_blending else 16
    base = regs[0x1c] & 0xffff
    target = (NativeComposition(base, alpha, compose) if compose and alpha < 16
              else Composition([base] * FRAME_SIZE, alpha))
    for depth in range(4):
        for layer in levels[depth]:
            layer.draw(target)
        if control & TEXT3_ENABLE and text3_frame is not None and depth == (regs[0x3c] >> 12) & 3:
            for y, row in enumerate(text3_frame):
                if row:
                    paint_row(target, rgb565_runs(row), 0, y, PANEL_WIDTH, False, False)
        for descriptor in sprites[depth]:
            draw_sprite(cpu, target, segment, palette, descriptor)
    return target.pixels

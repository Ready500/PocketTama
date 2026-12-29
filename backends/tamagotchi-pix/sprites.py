# SPDX-License-Identifier: GPL-3.0-or-later
"""Indexed pixel and sprite descriptor formats for the Sonix PPU."""

import struct
from functools import lru_cache
from itertools import chain

SPRITE_PALETTE = 0x40054800
SPRITE_TABLE = 0x40056800
SPRITE_COUNT = 256
SPRITE_ENABLE = 4
COLOR_DEPTHS = {0: 2, 1: 4, 3: 8}
PIXEL_INDICES = {
    depth: tuple(tuple((byte >> bit) & ((1 << depth) - 1) for bit in range(0, 8, depth))
                 for byte in range(256))
    for depth in COLOR_DEPTHS.values()
}


def signed_coordinate(word):
    value = word & 0x3ff
    return value - 0x400 if value & 0x200 else value


@lru_cache(maxsize=128)
def decode_palette(palette):
    return tuple(
        None if color & 0x8000 else
        ((color & 0x7fe0) << 1) | ((color & 0x0200) >> 4) | (color & 0x001f)
        for color in struct.unpack(f"<{len(palette) // 2}H", palette)
    )


@lru_cache(maxsize=128)
def decode_rows(bitmap, palette, width, height, depth, sprite=True):
    """Cache runs of opaque RGB565 pixels for each row of a sprite."""
    colors = decode_palette(palette)
    unpack = PIXEL_INDICES[depth]
    lookup = colors.__getitem__
    indices_for_byte = unpack.__getitem__
    stride = width * depth // 8
    # The font uploader reverses pairs of 16-bit scanlines.
    row_swap = int(sprite and depth == 2 and width == 8)
    rows = []
    for y in range(height):
        offset = (y ^ row_swap) * stride
        packed = bitmap[offset:offset + stride]
        indexes = packed if depth == 8 else chain.from_iterable(map(indices_for_byte, packed))
        pixels = tuple(map(lookup, indexes))
        if None not in pixels:
            rows.append(((0, width, pixels),) if pixels else ())
            continue
        runs = []
        run = []
        start = 0
        for x, color in enumerate(pixels):
            if color is not None:
                if not run:
                    start = x
                run.append(color)
            elif run:
                runs.append((start, x, tuple(run)))
                run.clear()
        if run:
            runs.append((start, width, tuple(run)))
        rows.append(tuple(runs))
    return tuple(rows)

# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic camera source in the Pix capture controller's packed YUV format."""

import struct
import sys
from functools import lru_cache


def decode_jpeg_yuyv(data):
    if sys.platform == "win32":
        from windows_jpeg import decode_yuyv_with_size
        return decode_yuyv_with_size(data)

    if sys.platform.startswith("linux"):
        try:
            from turbo_jpeg import decode
        except (ImportError, OSError):
            pass
        else:
            return decode(data)

    from io import BytesIO
    try:
        from PIL import Image
        with Image.open(BytesIO(data), formats=["JPEG"]) as image:
            width, height = image.size
            if not (2 <= width <= 640 and width % 2 == 0 and 1 <= height <= 480):
                return None
            source = image.convert("YCbCr").tobytes()
    except (ImportError, OSError, ValueError):
        return None
    output = bytearray()
    for i in range(0, len(source), 6):
        y1, u1, v1, y2, u2, v2 = source[i:i+6]
        output.extend((16 + (y1*219 + 127)//255, 16 + ((u1+u2)*224 + 255)//510,
                       16 + (y2*219 + 127)//255, 16 + ((v1+v2)*224 + 255)//510))
    return bytes(output), width, height


def image_source(path):
    """Load a JPEG as a reusable packed camera source."""

    with path.open("rb") as file:
        data = file.read(4 * 1024 * 1024 + 1)
    if len(data) > 4 * 1024 * 1024 or not data.startswith(b"\xff\xd8"):
        raise ValueError("Camera image must be a JPEG of at most 4 MiB")
    frame = decode_jpeg_yuyv(data)
    if frame is None:
        raise ValueError("Camera image requires a JPEG decoder and an even width up to 640×480")
    pixels, source_width, source_height = frame

    @lru_cache(maxsize=4)
    def frame_source(width, height):
        return resize_yuyv(pixels, source_width, source_height, width, height)

    return frame_source


def resize_yuyv(pixels, source_width, source_height, width, height):
    if (width, height) == (source_width, source_height):
        return pixels
    columns = [x * source_width // width for x in range(width)]
    result = bytearray()
    for y in range(height):
        row = (y * source_height // height) * source_width * 2
        for x in range(0, width, 2):
            first, second = columns[x:x + 2]
            pair = row + (first & ~1) * 2
            result.extend((pixels[row + first * 2], pixels[pair + 1],
                           pixels[row + second * 2], pixels[pair + 3]))
    return bytes(result)


@lru_cache(maxsize=4)
def test_pattern(width, height):
    """Return a grayscale YUYV frame with a crosshair and a horizontal ramp."""
    if width <= 0 or height <= 0:
        return b""
    row = bytearray(b"\x00\x80" * width)
    row[::2] = bytes(224 if abs(x - width // 2) < 3 else 32 + 160*x//width
                     for x in range(width))
    top, bottom = max(0, height//2 - 2), min(height, height//2 + 3)
    return bytes(row)*top + b"\xe0\x80"*(width*(bottom-top)) + bytes(row)*(height-bottom)


@lru_cache(maxsize=256)
def yuyv_row(data):
    """Convert complete YUYV pairs to RGB565."""
    pixels = []
    for pair in range(0, len(data), 4):
        y0, u, y1, v = data[pair:pair + 4]
        cb, cr = u - 128, v - 128
        for sample in (y0, y1):
            luma = 298 * max(0, sample - 16)
            red = max(0, min(255, (luma + 409 * cr + 128) >> 8))
            green = max(0, min(255, (luma - 100 * cb - 208 * cr + 128) >> 8))
            blue = max(0, min(255, (luma + 516 * cb + 128) >> 8))
            pixels.append((red >> 3) << 11 | (green >> 2) << 5 | (blue >> 3))
    return tuple(pixels)


@lru_cache(maxsize=4096)
def rgb565_components(pixel):
    red, green, blue = pixel >> 11, (pixel >> 5) & 63, pixel & 31
    r = (red << 3) | (red >> 2)
    g = (green << 2) | (green >> 4)
    b = (blue << 3) | (blue >> 2)
    return (
        ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16,
        ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128,
        ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128,
    )


def rgb565_to_yuyv(data):
    pixels = bytearray()
    for first, second in struct.iter_unpack("<HH", data):
        y0, u0, v0 = rgb565_components(first)
        y1, u1, v1 = rgb565_components(second)
        pixels.extend((y0, (u0 + u1 + 1) // 2, y1, (v0 + v1 + 1) // 2))
    return pixels

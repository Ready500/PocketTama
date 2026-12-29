# SPDX-License-Identifier: GPL-3.0-or-later
"""Use the Windows image decoder for complete JPEG streams."""

import ctypes as c
import sys


class Startup(c.Structure):
    _fields_ = [
        ("version", c.c_uint32), ("debug_callback", c.c_void_p),
        ("no_background_thread", c.c_int), ("no_external_codecs", c.c_int),
    ]


def decode_yuyv(jpeg):
    """Return bounded, packed YUYV pixels, or None for unsupported images."""
    frame = decode_yuyv_with_size(jpeg)
    if frame is not None:
        return frame[0]


def decode_yuyv_with_size(jpeg):
    if sys.platform != "win32":
        return None
    gdi = c.WinDLL("gdiplus")
    shell = c.WinDLL("shlwapi")
    shell.SHCreateMemStream.argtypes = (c.c_char_p, c.c_uint)
    shell.SHCreateMemStream.restype = c.c_void_p
    gdi.GdiplusStartup.argtypes = (c.POINTER(c.c_size_t), c.POINTER(Startup), c.c_void_p)
    gdi.GdiplusShutdown.argtypes = (c.c_size_t,)
    gdi.GdipCreateBitmapFromStream.argtypes = (c.c_void_p, c.POINTER(c.c_void_p))
    gdi.GdipDisposeImage.argtypes = (c.c_void_p,)
    gdi.GdipGetImageWidth.argtypes = gdi.GdipGetImageHeight.argtypes = (
        c.c_void_p, c.POINTER(c.c_uint),
    )
    gdi.GdipBitmapGetPixel.argtypes = (c.c_void_p, c.c_int, c.c_int, c.POINTER(c.c_uint32))
    token = c.c_size_t()
    if gdi.GdiplusStartup(c.byref(token), c.byref(Startup(1, None, 0, 1)), None):
        return None
    stream = None
    image = c.c_void_p()
    try:
        stream = shell.SHCreateMemStream(jpeg, len(jpeg))
        if not stream or gdi.GdipCreateBitmapFromStream(stream, c.byref(image)):
            return None
        width, height = c.c_uint(), c.c_uint()
        if (gdi.GdipGetImageWidth(image, c.byref(width))
                or gdi.GdipGetImageHeight(image, c.byref(height))
                or not (2 <= width.value <= 640 and width.value % 2 == 0
                        and 1 <= height.value <= 480)):
            return None
        pixels = read_pixels(gdi.GdipBitmapGetPixel, image, width.value, height.value)
        if pixels is not None:
            return pixels, width.value, height.value
    finally:
        if image:
            gdi.GdipDisposeImage(image)
        if stream:
            vtable = c.cast(stream, c.POINTER(c.POINTER(c.c_void_p)))[0]
            release = c.WINFUNCTYPE(c.c_ulong, c.c_void_p)(vtable[2])
            release(stream)
        gdi.GdiplusShutdown(token)


def read_pixels(get_pixel, image, width, height):
    pixels = bytearray()
    color = c.c_uint32()
    output = c.byref(color)
    for y in range(height):
        row = []
        for x in range(width):
            if get_pixel(image, x, y, output):
                return None
            red, green, blue = (color.value >> 16) & 255, (color.value >> 8) & 255, color.value & 255
            row.append((
                ((66 * red + 129 * green + 25 * blue + 128) >> 8) + 16,
                ((-38 * red - 74 * green + 112 * blue + 128) >> 8) + 128,
                ((112 * red - 94 * green - 18 * blue + 128) >> 8) + 128,
            ))
        for first, second in zip(row[::2], row[1::2]):
            pixels.extend((first[0], (first[1] + second[1] + 1) // 2,
                           second[0], (first[2] + second[2] + 1) // 2))
    return bytes(pixels)

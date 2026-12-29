# SPDX-License-Identifier: GPL-3.0-or-later
"""Use Sailfish's libjpeg-turbo for the Pix JPEG peripheral."""

import ctypes as c

lib = c.CDLL("libturbojpeg.so.0")
lib.tjInitDecompress.restype = c.c_void_p
lib.tjDestroy.argtypes = [c.c_void_p]
_input = [c.c_void_p, c.c_char_p, c.c_ulong]
lib.tjDecompressHeader3.argtypes = _input + [c.POINTER(c.c_int)] * 4
lib.tjDecompress2.argtypes = _input + [c.c_void_p] + [c.c_int] * 5


def decode(data):
    handle = lib.tjInitDecompress()
    if not handle:
        return None
    try:
        info = [c.c_int() for _ in range(4)]
        if lib.tjDecompressHeader3(handle, data, len(data), *info):
            return None
        width, height = (v.value for v in info[:2])
        if not (2 <= width <= 640 and width % 2 == 0 and 1 <= height <= 480):
            return None
        pixels = c.create_string_buffer(width * height * 3)
        # TJPF_RGB, contiguous rows. Use the same limited-range conversion
        # as PixCameraSurface and share chroma between adjacent pixels.
        if lib.tjDecompress2(handle, data, len(data), pixels, width, 0, height, 0, 0):
            return None
        rgb = pixels.raw
        out = bytearray()
        for i in range(0, len(rgb), 6):
            r, g, b, x, y, z = rgb[i:i+6]
            out.extend((16 + ((66*r + 129*g + 25*b + 128) >> 8),
                        128 + ((-38*(r+x) - 74*(g+y) + 112*(b+z) + 256) >> 9),
                        16 + ((66*x + 129*y + 25*z + 128) >> 8),
                        128 + ((112*(r+x) - 94*(g+y) - 18*(b+z) + 256) >> 9)))
        return bytes(out), width, height
    finally:
        lib.tjDestroy(handle)

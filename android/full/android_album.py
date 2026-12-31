# SPDX-License-Identifier: GPL-3.0-or-later
"""Decode Pix photos through the Qt JPEG plugin bundled in the Android APK."""
import ctypes as c


def decoder(library):
    decode = c.CDLL(library).pix_album_decode
    decode.argtypes = [c.c_char_p, c.c_int, c.c_void_p, c.c_int, c.POINTER(c.c_int)]
    decode.restype = c.c_int

    def decode_yuyv(data):
        if not 4 <= len(data) <= 1024 * 1024 + 4096:
            return None
        pixels = c.create_string_buffer(640 * 480 * 2)
        dimensions = (c.c_int * 2)()
        n = decode(bytes(data), len(data), pixels, len(pixels), dimensions)
        if not n:
            return None
        return pixels[:n], dimensions[0], dimensions[1]

    return decode_yuyv

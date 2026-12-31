# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the Pix album DMA path through the Sailfish JPEG input ABI."""
import ctypes as c
import unittest
from unittest.mock import Mock, patch
from jpeg_stream import stored_scan_header
from native_board import ImageHost


class AlbumTests(unittest.TestCase):
    def test_album_sources(self):
        # Minimal marker stream for the DMA parser, not a decodable photo.
        header = b"\xff\xd8\xff\xc0\x00\x08\x08\0\1\0\2\0\xff\xda\0\2"
        scan = bytes(range(40)) + b"\xff\xd9"
        image = header + scan
        def decode(data):
            c.c_char_p.from_param(data)  # turbo_jpeg.tjDecompressHeader3
            self.assertEqual(data, image)
            return b"\x10\x80\x10\x80", 2, 1
        for source in ("flash", "ram", "complete"):
            with self.subTest(source=source), patch("camera_image.decode_jpeg_yuyv", decode):
                cpu = Mock()
                cpu.mem_read.return_value = bytearray(header if source == "ram" else b"")
                blocks = [bytearray(b"padding" + image)]
                host = ImageHost(None, cpu, [(0, 4096, None)],
                                 lambda s: stored_scan_header(blocks, s), None, None)
                payload = (image if source == "complete" else scan) + b"padding"
                buf = c.create_string_buffer(payload)
                host.event(8, 1, None, 0)
                host.event(9, 64, buf, len(payload))
                self.assertEqual(host.event(10, 1, buf, len(payload)), 4)
                self.assertEqual(c.string_at(host.event(11, 1, None, 0), 4), decode(image)[0])

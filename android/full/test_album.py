# SPDX-License-Identifier: GPL-3.0-or-later
"""Host regression test. Pass a host build of album.cpp and Pix .flash fixtures."""
import ctypes
import sys
from pathlib import Path

import android_album

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "backends/tamagotchi-pix"))
from jpeg_stream import jpeg_end, scan_start, stored_scan_header


def blocks(path):
    data = path.read_bytes()
    previous = None
    block = bytearray()
    for i in range(len(data) % 4100, len(data), 4100):
        address = int.from_bytes(data[i:i+4], "little")
        if block and address != previous + 4096:
            yield block
            block = bytearray()
        block.extend(data[i+4:i+4100])
        previous = address
    yield block


def main(library, *files):
    decode = android_album.decoder(str(Path(library).resolve()))
    assert decode(b"") is None
    assert decode(b"bad jpeg") is None
    count = 0
    for path in files:
        for block in blocks(Path(path)):
            start = block.find(b"\xff\xd8")
            while start >= 0:
                data = block[start:]
                start = block.find(b"\xff\xd8", start + 2)
                offset, end = scan_start(data), jpeg_end(data)
                if not offset or not end:
                    continue
                scan = bytes(data[offset:end])
                header = bytes(stored_scan_header([block], scan))
                ctypes.c_char_p.from_param(header + scan)
                frame = decode(header + scan)
                assert frame and frame == decode(data[:end])
                pixels, width, height = frame
                assert len(pixels) == width * height * 2
                count += 1
    assert count, "No complete JPEG entries in fixtures"
    print(count, "album entries verified")


if __name__ == "__main__":
    main(*sys.argv[1:])

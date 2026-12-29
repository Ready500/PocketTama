# SPDX-License-Identifier: GPL-3.0-or-later
"""Find the end of one JPEG image in a padded DMA stream."""

HEADER_LIMIT = 4096


def scan_start(data):
    """Return the first scan offset for a baseline JPEG header."""
    if not data.startswith(b"\xff\xd8"):
        return None
    pos = 2
    seen_frame = False
    while pos + 4 <= len(data) and data[pos] == 0xff:
        marker = data[pos + 1]
        if marker in (0, 0xd8, 0xd9, 0xff) or 0xd0 <= marker <= 0xd7:
            return None
        length = data[pos + 2] << 8 | data[pos + 3]
        if length < 2:
            return None
        end = pos + 2 + length
        if end > len(data):
            return None
        if marker == 0xc0:
            seen_frame = length >= 8 and data[pos + 4] == 8
        elif marker == 0xda:
            return end if seen_frame else None
        pos = end
    return None


def preceding_header(cpu, ranges, address):
    """Find a JPEG header whose first scan begins exactly at the DMA source."""
    for low, high, _ in ranges:
        if low < address < high:
            prefix = cpu.mem_read(max(low, address - HEADER_LIMIT), min(HEADER_LIMIT, address - low))
            offset = prefix.rfind(b"\xff\xd8")
            while offset >= 0:
                header = prefix[offset:]
                if scan_start(header) == len(header):
                    return header
                offset = prefix.rfind(b"\xff\xd8", 0, offset)
            break
    return b""


def stored_scan_header(blocks, scan):
    """Find the header of a stored JPEG by its first entropy-coded bytes."""
    prefix = bytes(scan[:32])
    if len(prefix) < 32:
        return b""
    for block in blocks:
        start = block.find(b"\xff\xd8")
        while start >= 0:
            offset = scan_start(block[start:start + HEADER_LIMIT])
            if offset is not None and block.startswith(prefix, start + offset):
                return block[start:start + offset]
            start = block.find(b"\xff\xd8", start + 2)
    return b""


def jpeg_end(data):
    if not data.startswith(b"\xff\xd8"):
        return None

    pos = 2
    in_scan = False
    while pos < len(data):
        if in_scan:
            pos = data.find(b"\xff", pos)
            if pos < 0:
                return None
        elif data[pos] != 0xff:
            return None
        while pos < len(data) and data[pos] == 0xff:
            pos += 1
        if pos == len(data):
            return None
        marker = data[pos]
        pos += 1
        if marker == 0xd9:
            return pos
        if in_scan and (marker == 0 or 0xd0 <= marker <= 0xd7):
            continue
        if pos + 2 > len(data):
            return None
        length = data[pos] << 8 | data[pos + 1]
        if length < 2 or pos + length > len(data):
            return None
        pos += length
        in_scan = marker == 0xda
    return None

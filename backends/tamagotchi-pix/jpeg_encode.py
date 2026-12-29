# SPDX-License-Identifier: GPL-3.0-or-later
"""Baseline JPEG scan encoder for packed YUYV and guest-supplied tables."""

import math
import struct

from jpeg_stream import scan_start


ZIGZAG = tuple(
    y * 8 + x
    for diagonal in range(15)
    for y in (range(min(7, diagonal), max(-1, diagonal - 8), -1)
              if diagonal % 2 == 0 else range(max(0, diagonal - 7), min(7, diagonal) + 1))
    for x in (diagonal - y,)
)
BASIS = tuple(tuple(math.cos((2 * sample + 1) * frequency * math.pi / 16)
                    * (0.5 if frequency else math.sqrt(0.125))
                    for sample in range(8)) for frequency in range(8))
LUMA = tuple(max(0, min(255, round((value - 16) * 255 / 219))) - 128 for value in range(256))
CHROMA = tuple(max(-128, min(127, round((value - 128) * 255 / 224))) for value in range(256))


def parse_tables(header):
    end = scan_start(header)
    if end is None:
        return None
    quant, huffman = {}, {}
    frame = scan = None
    pos = 2
    while pos < end:
        marker = header[pos + 1]
        length = int.from_bytes(header[pos + 2:pos + 4], "big")
        data = header[pos + 4:pos + 2 + length]
        pos += length + 2
        if marker == 0xdb:
            if len(data) % 65:
                return None
            for offset in range(0, len(data), 65):
                table = data[offset + 1:offset + 65]
                if data[offset] > 3 or not all(table):
                    return None
                quant[data[offset]] = table
        elif marker == 0xc4:
            offset = 0
            while offset < len(data):
                if offset + 17 > len(data):
                    return None
                sizes = data[offset + 1:offset + 17]
                symbols = data[offset + 17:offset + 17 + sum(sizes)]
                if len(symbols) != sum(sizes):
                    return None
                table = {}
                code = index = 0
                for bits, count in enumerate(sizes, 1):
                    if code + count > 1 << bits:
                        return None
                    for symbol in symbols[index:index + count]:
                        table[symbol] = code, bits
                        code += 1
                    index += count
                    code <<= 1
                huffman[data[offset]] = table
                offset += 17 + len(symbols)
        elif marker == 0xc0:
            frame = data
        elif marker == 0xda:
            scan = data
        elif marker == 0xdd and data != b"\0\0":
            return None
    if (frame is None or scan is None or len(frame) != 15 or len(scan) != 10
            or frame[5] != 3 or scan[0] != 3 or scan[-3:] != b"\0\x3f\0"):
        return None
    height, width = struct.unpack_from(">HH", frame, 1)
    components = tuple(zip(frame[6::3], frame[7::3], frame[8::3]))
    if ([sample for _, sample, _ in components] != [0x21, 0x11, 0x11]
            or tuple(scan[1:7:2]) != tuple(cid for cid, _, _ in components)
            or not (2 <= width <= 640 and width % 2 == 0 and 1 <= height <= 480)):
        return None
    try:
        tables = tuple((quant[qt], huffman[sel >> 4], huffman[0x10 | (sel & 15)])
                       for (_, _, qt), sel in zip(components, scan[2:7:2]))
    except KeyError:
        return None
    return width, height, tables


class BitWriter:
    def __init__(self):
        self.data = bytearray()
        self.bits = self.size = 0

    def push(self, value, size):
        self.bits = (self.bits << size) | value
        self.size += size
        while self.size >= 8:
            self.size -= 8
            byte = self.bits >> self.size
            self.bits &= (1 << self.size) - 1
            self.data.append(byte)
            if byte == 0xff:
                self.data.append(0)

    def coefficient(self, value, table, run=0):
        size = abs(value).bit_length()
        self.push(*table[run << 4 | size])
        if size:
            self.push(value if value >= 0 else value + (1 << size) - 1, size)

    def block(self, samples, tables, previous):
        quant, dc, ac = tables
        horizontal = [[sum(a * b for a, b in zip(row, basis)) for basis in BASIS] for row in samples]
        columns = tuple(zip(*horizontal))
        coefficients = [
            round(sum(a * b for a, b in zip(columns[index % 8], BASIS[index // 8])) / scale)
            for index, scale in zip(ZIGZAG, quant)
        ]
        self.coefficient(coefficients[0] - previous, dc)
        run = 0
        for value in coefficients[1:]:
            if not value:
                run += 1
                continue
            while run >= 16:
                self.push(*ac[0xf0])
                run -= 16
            self.coefficient(value, ac, run)
            run = 0
        if run:
            self.push(*ac[0])
        return coefficients[0]

    def finish(self):
        padding = (-self.size) % 8
        self.push((1 << padding) - 1, padding)
        return bytes(self.data) + b"\xff\xd9"


def encode_scan(pixels, header):
    """Encode the scan and end marker for the JPEG header supplied by the guest."""
    parsed = parse_tables(header)
    if parsed is None:
        return None
    width, height, tables = parsed
    if len(pixels) != width * height * 2:
        return None
    writer = BitWriter()
    previous = [0, 0, 0]
    try:
        for top in range(0, height, 8):
            for left in range(0, width, 16):
                blocks = [[], [], [], []]
                for y in range(top, top + 8):
                    row = min(y, height - 1) * width * 2
                    pairs = [row + min(x, width - 2) * 2 for x in range(left, left + 16, 2)]
                    luma = [LUMA[pixels[row + min(x, width - 1) * 2]]
                            for x in range(left, left + 16)]
                    blocks[0].append(luma[:8])
                    blocks[1].append(luma[8:])
                    blocks[2].append([CHROMA[pixels[offset + 1]] for offset in pairs])
                    blocks[3].append([CHROMA[pixels[offset + 3]] for offset in pairs])
                for block, component in zip(blocks, (0, 0, 1, 2)):
                    previous[component] = writer.block(block, tables[component], previous[component])
    except KeyError:
        return None
    return writer.finish()

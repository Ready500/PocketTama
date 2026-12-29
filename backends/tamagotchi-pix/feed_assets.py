# SPDX-License-Identifier: GPL-3.0-or-later
"""Restore the food graphics archive if the Pix scene enters without bank 7."""

import struct


ARCHIVE_ROOT = 0x200000
FOOD_ARCHIVE = 0x13
GRAPHICS_SECTION = 1
FOOD_BANK = 0x3000e480
FOOD_ASSET_BASE = 0x30800000
ASSET_LOOKUP = 0x25f6


def archive_entry(flash, base, index):
    magic, entries = struct.unpack_from("<HH", flash, base)
    if magic != 0x3232 or index >= entries:
        raise ValueError("invalid Pix archive index")
    _, offset, size, expanded = struct.unpack_from("<4I", flash, base + 4 + 16 * index)
    if not offset or not size or base + offset + size > len(flash):
        raise ValueError("invalid Pix archive item")
    return base + offset, size, expanded


def lz4_block(data, limit):
    result = bytearray()
    pos = 0

    def length(value):
        nonlocal pos
        if value == 15:
            while True:
                extra = data[pos]
                pos += 1
                value += extra
                if extra != 255:
                    break
        return value

    while pos < len(data):
        token = data[pos]
        pos += 1
        literals = length(token >> 4)
        if pos + literals > len(data) or len(result) + literals > limit:
            raise ValueError("invalid Pix LZ4 literals")
        result.extend(data[pos:pos + literals])
        pos += literals
        if pos == len(data):
            break
        offset, = struct.unpack_from("<H", data, pos)
        pos += 2
        count = length(token & 15) + 4
        if not 0 < offset <= len(result) or len(result) + count > limit:
            raise ValueError("invalid Pix LZ4 match")
        pattern = result[-offset:]
        result.extend((pattern * ((count + offset - 1) // offset))[:count])
    return result


def food_graphics(flash):
    archive, _, _ = archive_entry(flash, ARCHIVE_ROOT, FOOD_ARCHIVE)
    start, size, expanded = archive_entry(flash, archive, GRAPHICS_SECTION)
    frame = flash[start:start + size]
    if frame[:6] != b"\x04\x22\x4d\x18\x60\x40" or not 16 <= expanded <= 0x40000:
        raise ValueError("unsupported Pix graphics archive compression")
    result = bytearray()
    pos = 7
    while pos + 4 <= len(frame):
        block, = struct.unpack_from("<I", frame, pos)
        pos += 4
        if block == 0:
            if len(result) == expanded and pos == len(frame):
                return result
            break
        length = block & 0x7fffffff
        if not 0 < length <= 65536 or pos + length > len(frame):
            break
        data = frame[pos:pos + length]
        pos += length
        if block & 0x80000000:
            if len(result) + length > expanded:
                break
            result.extend(data)
        else:
            result.extend(lz4_block(data, expanded - len(result)))
    raise ValueError("incomplete Pix graphics archive")


def install_food_bank(cpu, flash, hook_type, asset_register):
    bank = None

    def load(core, _address, _size, _data):
        nonlocal bank
        asset = core.reg_read(asset_register)
        if asset >> 12 != 7 or any(core.mem_read(FOOD_BANK, 16)):
            return
        if bank is None:
            blob = food_graphics(flash)
            # The decompressed section starts after the loader's allocation prefix.
            offsets = struct.unpack_from("<4I", blob)
            if any(not 16 <= offset < len(blob) for offset in offsets):
                raise ValueError("invalid Pix food graphics section")
            core.mem_map(FOOD_ASSET_BASE, (len(blob) + 0xfff) & ~0xfff)
            core.mem_write(FOOD_ASSET_BASE, bytes(blob))
            bank = struct.pack("<4I", *(FOOD_ASSET_BASE + n for n in reversed(offsets)))
        core.mem_write(FOOD_BANK, bank)

    cpu.hook_add(hook_type, load, begin=ASSET_LOOKUP, end=ASSET_LOOKUP)

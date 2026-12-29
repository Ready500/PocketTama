# SPDX-License-Identifier: GPL-3.0-or-later
"""Linear memory transfers on the two Sonix general-purpose DMA channels."""

import struct


COPY_DMA_BASE = 0x40020000
BUSY = 1
CHANNEL_SIZE = 0x10


def in_memory(ranges, start, size, writable=False):
    return any(low <= start and start + size <= high and (write or not writable)
               for low, high, write in ranges)


class CopyDma:
    def __init__(self, cpu, read_hook, write_hook, memory_ranges):
        self.memory_ranges = memory_ranges
        self.completed = set()
        self.bytes_copied = 0
        cpu.mem_map(COPY_DMA_BASE, 0x1000)
        for channel in (COPY_DMA_BASE, COPY_DMA_BASE + CHANNEL_SIZE):
            control = channel + 8
            cpu.hook_add(read_hook, self.read_control, begin=control, end=control + 3)
            cpu.hook_add(write_hook, self.write_control, begin=control, end=control + 3)

    def write_control(self, cpu, _access, address, size, value, _data):
        if size != 4 or address not in (COPY_DMA_BASE + 8, COPY_DMA_BASE + CHANNEL_SIZE + 8):
            return
        self.completed.discard(address)
        if not value & BUSY:
            return
        destination, count, _, source = struct.unpack("<4I", cpu.mem_read(address - 8, 16))
        if (count and in_memory(self.memory_ranges, source, count)
                and in_memory(self.memory_ranges, destination, count, writable=True)):
            cpu.mem_write(destination, bytes(cpu.mem_read(source, count)))
            self.completed.add(address)
            self.bytes_copied += count

    def read_control(self, cpu, _access, address, size, _value, _data):
        if size == 4 and address in self.completed:
            value, = struct.unpack("<I", cpu.mem_read(address, 4))
            cpu.mem_write(address, struct.pack("<I", value & ~BUSY))
            self.completed.discard(address)

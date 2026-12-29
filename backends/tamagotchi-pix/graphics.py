# SPDX-License-Identifier: GPL-3.0-or-later
"""Sonix graphics RAM, DMA fill and the display refresh interrupt."""

import ctypes
import struct

from dma import in_memory
GRAPHICS_REGISTERS = 0x40050000
GRAPHICS_RAM = 0x40051000
GRAPHICS_RAM_END = 0x40058000
DMA_CONTROL = GRAPHICS_REGISTERS + 0x54
DMA_BUSY = 0x8000
LCD_CONTROL = GRAPHICS_REGISTERS + 0xc0
LCD_PPU_TRANSFER = 0x0100
DISPLAY_INTERRUPT_ENABLE = GRAPHICS_REGISTERS + 0xb0
DISPLAY_INTERRUPT_STATUS = GRAPHICS_REGISTERS + 0xb4
DISPLAY_INTERRUPT_BIT = 2
DISPLAY_IRQ = 4
HBLANK_INTERRUPT_BIT = 1
HBLANK_IRQ = 5
# Estimated transfer period in board milliseconds, shared with Text3.
# See docs/PIX_VIDEO_BENCHMARK.md for the setup and orbit measurements.
DISPLAY_TICK_INTERVAL = 9


class GraphicsMemory:
    def __init__(self, cpu, read_hook, write_hook, memory_ranges=(), gate=None):
        self.cpu = cpu
        self.fills = 0
        self.copies = 0
        self.memory_ranges = (*memory_ranges, (GRAPHICS_RAM, GRAPHICS_RAM_END, True))
        self.interrupts = 0
        self.control_bytes = None
        self.next_refresh = None
        self.ppu_enabled = False
        self.refresh_pending = False
        self.hblank_pending = False
        self.in_blank = False
        self.vram = ctypes.create_string_buffer(GRAPHICS_RAM_END - GRAPHICS_RAM)
        from pix_cpu import PROT_ALL
        cpu.mem_map_ptr(GRAPHICS_RAM, len(self.vram), PROT_ALL, ctypes.addressof(self.vram))
        cpu.hook_add(read_hook, self.complete_fill, begin=DMA_CONTROL, end=DMA_CONTROL + 3)
        if gate is None or not gate.install_port(cpu, read_hook, "pix_display_status",
                                                 DISPLAY_INTERRUPT_STATUS, 4, self.status):
            cpu.hook_add(read_hook, self.read_status, begin=DISPLAY_INTERRUPT_STATUS,
                         end=DISPLAY_INTERRUPT_STATUS + 3)
        cpu.hook_add(write_hook, self.acknowledge, begin=DISPLAY_INTERRUPT_STATUS,
                     end=DISPLAY_INTERRUPT_STATUS + 3)

    def track_display_control(self, write_hook):
        # The host LCD busy-bit update only touches the low control byte.
        self.control_bytes = {address: self.cpu.mem_read(address, 1)[0]
                              for address in (LCD_CONTROL + 1, DISPLAY_INTERRUPT_ENABLE)}

        def record(_cpu, _access, address, size, value, watched):
            lane = watched - address
            if 0 <= lane < size:
                self.control_bytes[watched] = (value >> (8 * lane)) & 0xff

        for address in self.control_bytes:
            self.cpu.hook_add(write_hook, record, address, begin=address & ~3, end=address)

    def control_byte(self, address):
        if self.control_bytes is not None:
            return self.control_bytes[address]
        return self.cpu.mem_read(address, 1)[0]

    def tick(self, tick):
        self.in_blank = False
        self.ppu_enabled = bool(self.control_byte(LCD_CONTROL + 1) & (LCD_PPU_TRANSFER >> 8))
        if not self.ppu_enabled:
            self.next_refresh = None
            return
        interval = DISPLAY_TICK_INTERVAL
        if self.next_refresh is None:
            self.next_refresh = tick + interval
        elif tick >= self.next_refresh:
            self.next_refresh = tick + interval
            self.in_blank = True
            self.refresh_pending = True

    def irq_pending(self):
        return (self.refresh_pending
                and self.control_byte(DISPLAY_INTERRUPT_ENABLE) & DISPLAY_INTERRUPT_BIT)

    def hblank_irq_pending(self):
        return (self.hblank_pending
                and self.control_byte(DISPLAY_INTERRUPT_ENABLE) & HBLANK_INTERRUPT_BIT)

    def status(self, _kind=0, _byte=0):
        status = DISPLAY_INTERRUPT_BIT if self.in_blank or self.refresh_pending else 0
        return status | HBLANK_INTERRUPT_BIT if self.hblank_pending else status

    def read_status(self, cpu, _access, address, size, _value, _data):
        if size == 4:
            # The firmware also polls the display phase from thread mode.
            cpu.mem_write(address, struct.pack("<I", self.status()))

    def acknowledge(self, _cpu, _access, _address, size, value, _data):
        if size == 4 and value & DISPLAY_INTERRUPT_BIT:
            self.refresh_pending = False
        if size == 4 and value & HBLANK_INTERRUPT_BIT:
            self.hblank_pending = False

    def complete_fill(self, cpu, _access, _address, size, _value, _data):
        if size != 4:
            return
        control, source_low, source_high, dest_low, dest_high, count = struct.unpack(
            "<6I", cpu.mem_read(DMA_CONTROL, 24)
        )
        if not control & DMA_BUSY:
            return
        destination = ((dest_high & 0xffff) << 16) | (dest_low & 0xffff)
        length = ((count & 0x1fff) + 1) * 2
        if not (GRAPHICS_RAM <= destination <= GRAPHICS_RAM_END - length):
            return
        if destination & 1:
            return
        source = (source_high & 0xffff) << 16 | (source_low & 0xffff)
        if source_high & 0xffff:
            if not in_memory(self.memory_ranges, source, length):
                return
            data = bytes(cpu.mem_read(source, length))
            self.copies += 1
        else:
            data = struct.pack("<H", source_low & 0xffff) * (length // 2)
            self.fills += 1
        cpu.mem_write(destination, data)
        cpu.mem_write(DMA_CONTROL, struct.pack("<I", control & ~DMA_BUSY))

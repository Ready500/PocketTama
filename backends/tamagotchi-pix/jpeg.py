# SPDX-License-Identifier: GPL-3.0-or-later
"""Sonix JPEG setup registers and DMA request diagnostics."""

import struct

from dma import in_memory
from jpeg_encode import encode_scan
from jpeg_stream import jpeg_end, preceding_header
from camera_image import decode_jpeg_yuyv

JPEG_ENCODER = 0x40027000
JPEG_DECODER = 0x40028000
ENCODER_END_IRQ = 12
ENCODER_IRQS = (55, 56)
DECODER_IRQS = (13, 14)
TABLE_OFFSET = 0x10
TABLE_WRITE = 0x0800
END_OF_INPUT = 0x0400
TABLE_SIZE = 128
CODEC_ENABLE = 0x8000
SUBSAMPLING_422 = 0x1000
FRAME_COMPLETE = 0x8000
DMA_BUSY = 1
INPUT_LIMIT = 1024 * 1024


class JpegRegisters:
    def __init__(self, cpu, write_hook, base, mode, first_channel, irqs, memory_ranges):
        self.base = base
        self.mode = mode
        self.memory_ranges = memory_ranges
        self.input_control = base + 0x108
        self.input_irq = irqs[0]
        self.output_control = base + 0x118
        self.output_irq = irqs[1]
        self.input = bytearray()
        self.header = b""
        self.find_stored_header = None
        self.input_completion = self.output_check = False
        self.pending_irq = 0
        self.input_bytes = 0
        self.output_bytes = 0
        self.output_data = None
        self.output_offset = 0
        self.output_request = None
        self.raw_input_reported = False
        self.channels = {
            base + 0x108 + slot * 0x10: (first_channel + slot, irq)
            for slot, irq in enumerate(irqs)
        }
        self.control = 0
        self.table = bytearray(TABLE_SIZE)
        self.position = 0
        self.tables_loaded = 0
        self.dma_requests = {}
        cpu.mem_map(base, 0x1000)
        cpu.hook_add(write_hook, self.write_control, begin=base, end=base + 3)
        table_port = base + TABLE_OFFSET
        cpu.hook_add(write_hook, self.write_table, begin=table_port, end=table_port + 3)
        for control in self.channels:
            cpu.hook_add(write_hook, self.write_dma, begin=control, end=control + 3)

    def write_control(self, cpu, _access, address, size, value, _data):
        if address != self.base or size != 4:
            return
        if value & TABLE_WRITE and not self.control & TABLE_WRITE:
            self.position = 0
        if self.control & TABLE_WRITE and not value & TABLE_WRITE and self.position == TABLE_SIZE:
            self.tables_loaded += 1
        if self.control & CODEC_ENABLE and not value & CODEC_ENABLE:
            self.input.clear()
            self.header = b""
            self.input_completion = False
            self.pending_irq = 0
            self.output_data = self.output_request = None
            self.output_offset = 0
            self.output_check = False
            self.raw_input_reported = False
        if value & CODEC_ENABLE and not self.control & CODEC_ENABLE:
            status, = struct.unpack("<I", cpu.mem_read(self.base + 4, 4))
            cpu.mem_write(self.base + 4, struct.pack("<I", status & ~FRAME_COMPLETE))
        if self.mode == "encode" and value & CODEC_ENABLE and value & END_OF_INPUT:
            self.output_check = True
        self.control = value

    def write_table(self, _cpu, _access, address, size, value, _data):
        if (address == self.base + TABLE_OFFSET and size == 4 and self.control & TABLE_WRITE
                and self.position < TABLE_SIZE):
            self.table[self.position] = value & 0xff
            self.position += 1

    def write_dma(self, cpu, _access, address, size, value, _data):
        if (size != 4 or address not in self.channels
                or not value & 1 or not self.control & CODEC_ENABLE):
            return
        channel, irq = self.channels[address]
        buffer, count = struct.unpack("<II", cpu.mem_read(address - 8, 8))
        if (address == self.input_control and not self.input_completion
                and 0 < count <= INPUT_LIMIT - len(self.input)
                and in_memory(self.memory_ranges, buffer, count)):
            data = cpu.mem_read(buffer, count)
            if self.mode == "decode" and not self.input and not data.startswith(b"\xff\xd8"):
                self.header = preceding_header(cpu, self.memory_ranges, buffer)
                if not self.header and self.find_stored_header is not None:
                    self.header = self.find_stored_header(data)
            self.input.extend(data)
            self.input_bytes += count
            self.input_completion = True
            return
        if (address == self.output_control and self.control & SUBSAMPLING_422 and count
                and in_memory(self.memory_ranges, buffer, count, writable=True)):
            if self.mode == "encode" and self.output_data is None and not self.header:
                self.header = preceding_header(cpu, self.memory_ranges, buffer)
            if self.mode == "decode" or self.header:
                self.output_request = buffer, count
                self.output_check = True
                return
        if channel not in self.dma_requests:
            print(f"JPEG {self.mode} DMA {channel} (IRQ {irq}): address 0x{buffer:08x}, "
                  f"{count} bytes; transfer emulation pending", flush=True)
        self.dma_requests[channel] = (buffer, count)

    def finish_dma(self, cpu):
        if self.input_completion:
            self.complete_channel(cpu, self.input_control, self.input_irq)
            self.input_completion = False
            self.output_check = True
        if not self.output_check:
            return
        self.output_check = False
        if self.output_request is None:
            return
        if self.output_data is None:
            if self.mode == "encode":
                if self.control & END_OF_INPUT:
                    self.output_data = encode_scan(self.input, self.header) or b""
                    if not self.output_data:
                        print("JPEG encode: unsupported header or YUYV input size", flush=True)
            else:
                self.decode_input()
        address, count = self.output_request
        if not self.output_data or self.output_offset >= len(self.output_data):
            return
        if self.mode == "encode":
            count = min(count, len(self.output_data) - self.output_offset)
        end = self.output_offset + count
        if end > len(self.output_data):
            return
        cpu.mem_write(address, self.output_data[self.output_offset:end])
        if self.mode == "encode":
            cpu.mem_write(self.output_control - 4, struct.pack("<I", count))
        self.output_bytes += count
        self.output_offset = end
        self.output_request = None
        self.complete_channel(cpu, self.output_control, self.output_irq)
        if end == len(self.output_data):
            status, = struct.unpack("<I", cpu.mem_read(self.base + 4, 4))
            cpu.mem_write(self.base + 4, struct.pack("<I", status | FRAME_COMPLETE))
            if self.mode == "encode":
                self.pending_irq |= 1 << ENCODER_END_IRQ

    def decode_input(self):
        if self.header or self.input.startswith(b"\xff\xd8"):
            stream = self.header + self.input if self.header else self.input
            end = jpeg_end(stream)
            if end is not None:
                frame = decode_jpeg_yuyv(bytes(stream[:end]))
                self.output_data = frame[0] if frame else b""
        elif len(self.input) >= 2 and not self.raw_input_reported:
            print("JPEG decode: input has no SOI marker; raw scan decoding is pending", flush=True)
            self.raw_input_reported = True

    def complete_channel(self, cpu, address, irq):
        control, = struct.unpack("<I", cpu.mem_read(address, 4))
        cpu.mem_write(address, struct.pack("<I", control & ~DMA_BUSY))
        self.pending_irq |= 1 << irq

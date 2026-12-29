# SPDX-License-Identifier: GPL-3.0-or-later
"""Pix sensor setup bus and camera-interface register storage."""

import struct
from functools import lru_cache
from operator import itemgetter

from camera_image import rgb565_to_yuyv, test_pattern, yuyv_row
from i2c import map_controller


CAMERA_I2C = 0x40010000
CAPTURE_REGISTERS = 0x40025000
SCALER_REGISTERS = 0x40026000
CAMERA_FRAME_IRQ = 10
CAMERA_LINE_IRQ = 11
SCALER_INPUT_IRQ = 50
SCALER_OUTPUT_IRQ = 51
CAPTURE_ENABLE = 0x8000
LINE_BUFFER_MODE = 0x1000
LINE_CAPTURE_MODE = CAPTURE_ENABLE | LINE_BUFFER_MODE
EIGHT_LINE_BUFFER = 0x200
CIS_DMA = 0x40025110
SCALER_INPUT_DMA = SCALER_REGISTERS + 0x100
SCALER_OUTPUT_DMA = SCALER_REGISTERS + 0x110
CSC_MODE_MASK = 0xf100
CSC_RGB565_TO_YUYV = 0xf100
CSC_YUYV_TO_RGB565 = 0xe100
CSC_SCALE_ENABLE = 0x40
CSC_INPUT_ADDRESS = SCALER_REGISTERS + 0x18
CSC_OUTPUT_ADDRESS = SCALER_REGISTERS + 0x20
CSC_EXT_ADDRESS = 8
PIX_PHOTO_SLICE = 0x18005100
PIX_PHOTO_SIZE = 128
PIX_PHOTO_PLACEHOLDER = b"\x65\x29" * (PIX_PHOTO_SIZE * 8)
FRAME_INTERVAL = 33
# Conservative provisional rate that leaves firmware time to service the shutter.
LINE_RATE_HZ = 2000


def image_ram(address, size):
    return any(base <= address and address + size <= end for base, end in (
        (0x18000000, 0x18040000),
        (0x30000000, 0x30800000),
    ))


@lru_cache(maxsize=32)
def scaled_row_bytes(source_width, width):
    pairs = []
    for x in range(0, width, 2):
        first = x * source_width // width
        second = (x + 1) * source_width // width
        chroma = (first & ~1) * 2
        pairs.append((first * 2, chroma + 1, second * 2, chroma + 3))
    return itemgetter(*(index for pair in pairs for index in pair))


class CameraSensor:
    """Approximate the GC0308-compatible register interface used at startup."""

    ADDRESS = 0x21
    PAGE_SELECT = 0xfe
    CHIP_ID = 0x9b

    def __init__(self):
        self.registers = {}
        self.page = 0
        self.pointer = 0
        self.address_byte = True
        self.id_reads = 0

    def begin_write(self):
        self.address_byte = True

    def begin_read(self):
        pass

    def end_transfer(self):
        pass

    def write(self, value):
        if self.address_byte:
            self.pointer = value
            self.address_byte = False
            return
        if self.pointer == self.PAGE_SELECT:
            if value & 0x80:
                self.registers.clear()
            self.page = value & 1
        elif self.page != 0 or self.pointer != 0:
            self.registers[self.page, self.pointer] = value
        self.pointer = (self.pointer + 1) & 0xff

    def read(self):
        register = self.pointer
        self.pointer = (register + 1) & 0xff
        if self.page == 0 and register == 0:
            self.id_reads += 1
            return self.CHIP_ID
        if register == self.PAGE_SELECT:
            return self.page
        return self.registers.get((self.page, register), 0)


class Camera:
    def __init__(self, cpu, read_hook, write_hook, frame_source=test_pattern, gate=None):
        self.cpu = cpu
        self.sensor = CameraSensor()
        self.capturing = False
        self.capture_state_changed = False
        self.pending = False
        self.line_pending = False
        self.line_deadline = None
        self.interrupts = 0
        self.transferred = 0
        self.scaled_bytes = 0
        self.scaler_pending = set()
        self.scaler_offset = 0
        self.csc_output = bytearray()
        self.csc_bytes = 0
        self.allow_photo_placeholder = False
        self.photo_row = 0
        self.ready_frame = b""
        self.ready_stride = self.ready_height = 0
        self.scaled_slices = {}
        self.next_frame = 0
        self.frame_source = frame_source
        self.convert_yuyv = None
        self.scale_yuyv = None
        self.control_words = None
        self.frame = b""
        self.row = self.height = self.stride = self.rows_per_buffer = 0
        cpu.mem_map(CAPTURE_REGISTERS, 0x1000)
        cpu.mem_map(SCALER_REGISTERS, 0x1000)
        map_controller(cpu, read_hook, write_hook, CAMERA_I2C, self.sensor, gate)

    def track_controls(self, write_hook):
        # The guest is the only writer of these two MMIO words in the worker.
        # Keep their byte lanes current, including halfword and byte writes.
        self.control_words = {address: self.control(address)
                              for address in (CAPTURE_REGISTERS, SCALER_REGISTERS)}

        def watch(_cpu, _access, address, size, value, base):
            shift = 8 * (address - base)
            mask = ((1 << (size * 8)) - 1) << shift & 0xffffffff
            self.control_words[base] = (self.control_words[base] & ~mask) | ((value << shift) & mask)

        for base in self.control_words:
            self.cpu.hook_add(write_hook, watch, base, begin=base, end=base + 3)

    def control(self, address):
        if self.control_words is not None:
            return self.control_words[address]
        return struct.unpack("<I", self.cpu.mem_read(address, 4))[0]

    def tick(self, tick):
        csc_control = self.control(SCALER_REGISTERS)
        csc_mode = csc_control & CSC_MODE_MASK
        offline_csc = (csc_mode == CSC_RGB565_TO_YUYV
                       or (csc_mode == CSC_YUYV_TO_RGB565 and not csc_control & CSC_SCALE_ENABLE))
        if offline_csc:
            self.convert_photo(csc_mode == CSC_YUYV_TO_RGB565)
        else:
            if self.csc_output:
                self.csc_output.clear()
            self.photo_row = 0
        if not self.sensor.id_reads:
            return
        control = self.control(CAPTURE_REGISTERS)
        capturing = control & LINE_CAPTURE_MODE == LINE_CAPTURE_MODE
        self.capture_state_changed = capturing != self.capturing
        self.capturing = capturing
        if not capturing:
            if self.ready_frame and not offline_csc:
                self.scale(capture_stopped=True)
            self.row = 0
            self.line_deadline = None
            self.line_pending = self.pending = False
            return
        if self.ready_frame and not offline_csc:
            self.scale()
        if self.pending or self.line_pending:
            return
        if self.row or tick < self.next_frame:
            return
        _, length, dma = struct.unpack("<III", self.cpu.mem_read(CIS_DMA, 12))
        width, = struct.unpack("<I", self.cpu.mem_read(CAPTURE_REGISTERS + 0x10, 4))
        if not dma & 1 or not 2 <= width <= 640 or width % 2:
            return
        stride = width * 2
        height, remainder = divmod(length, stride)
        rows_per_buffer = 8 if control & EIGHT_LINE_BUFFER else 16
        if remainder or not 1 <= height <= 480 or height % rows_per_buffer:
            return
        self.frame = self.frame_source(width, height)
        if len(self.frame) != length:
            raise ValueError("camera source returned the wrong frame size")
        self.height, self.stride, self.rows_per_buffer = height, stride, rows_per_buffer
        self.next_frame = tick + FRAME_INTERVAL
        self.line_pending = True

    def service_line(self, instruction):
        if self.line_deadline is not None and instruction >= self.line_deadline:
            self.line_deadline = None
            control = self.control(CAPTURE_REGISTERS)
            if control & LINE_CAPTURE_MODE == LINE_CAPTURE_MODE:
                self.line_pending = True
            else:
                self.row = 0

    def scale(self, capture_stopped=False):
        """Complete the scaler's input and output DMA channels independently."""
        channels = self.cpu.mem_read(SCALER_INPUT_DMA, SCALER_OUTPUT_DMA - SCALER_INPUT_DMA + 12)
        for channel, irq in ((SCALER_INPUT_DMA, SCALER_INPUT_IRQ),
                             (SCALER_OUTPUT_DMA, SCALER_OUTPUT_IRQ)):
            destination, length, control = struct.unpack_from("<III", channels, channel - SCALER_INPUT_DMA)
            if not control & 1:
                continue
            if irq == SCALER_OUTPUT_IRQ and not self.write_scaled(destination, length):
                if not capture_stopped:
                    continue
                self.cpu.mem_write(channel + 8, struct.pack("<I", control & ~1))
                continue
            self.cpu.mem_write(channel + 8, struct.pack("<I", control & ~1))
            self.scaler_pending.add(irq)

    def csc_address(self, register):
        low, high = struct.unpack("<II", self.cpu.mem_read(register, 8))
        return (high & 0xffff) << 16 | (low & 0xffff)

    def convert_photo(self, decode=False):
        """Convert a guest-memory slice for the JPEG encoder or decoder."""
        source, length, control = struct.unpack("<III", self.cpu.mem_read(SCALER_INPUT_DMA, 12))
        if control & CSC_EXT_ADDRESS:
            source = self.csc_address(CSC_INPUT_ADDRESS)
        if (control & 1 and length and not length % 4 and image_ram(source, length)
                and len(self.csc_output) + length <= 0x10000):
            rgb = self.cpu.mem_read(source, length)
            photo_width, = struct.unpack("<I", self.cpu.mem_read(SCALER_REGISTERS + 0x28, 4))
            if decode:
                self.csc_output.extend(struct.pack(f"<{length // 2}H", *yuyv_row(bytes(rgb))))
            elif (self.allow_photo_placeholder and self.ready_frame and source == PIX_PHOTO_SLICE
                    and photo_width == PIX_PHOTO_SIZE and rgb == PIX_PHOTO_PLACEHOLDER):
                # This firmware currently hands the CSC a constant placeholder
                # slice. Feed the last complete sensor image through the CSC
                # output until the original snapshot transfer is modeled.
                self.csc_output.extend(self.scaled_yuyv(PIX_PHOTO_SIZE, PIX_PHOTO_SIZE, self.photo_row, 8))
                self.photo_row = (self.photo_row + 8) % PIX_PHOTO_SIZE
            else:
                self.csc_output.extend(rgb565_to_yuyv(rgb))
            self.cpu.mem_write(SCALER_INPUT_DMA + 8, struct.pack("<I", control & ~1))
            self.scaler_pending.add(SCALER_INPUT_IRQ)

        destination, length, control = struct.unpack("<III", self.cpu.mem_read(SCALER_OUTPUT_DMA, 12))
        if not control & 1 or not 0 < length <= len(self.csc_output):
            return
        if control & CSC_EXT_ADDRESS:
            destination = self.csc_address(CSC_OUTPUT_ADDRESS)
        if image_ram(destination, length):
            self.cpu.mem_write(destination, bytes(self.csc_output[:length]))
            del self.csc_output[:length]
            self.csc_bytes += length
            self.cpu.mem_write(SCALER_OUTPUT_DMA + 8, struct.pack("<I", control & ~1))
            self.scaler_pending.add(SCALER_OUTPUT_IRQ)

    def write_scaled(self, address, length):
        if not length or not image_ram(address, length):
            return False
        width, height = struct.unpack("<II", self.cpu.mem_read(SCALER_REGISTERS + 0x2c, 8))
        if not 2 <= width <= 640 or width % 2 or not 1 <= height <= 480:
            return False
        stride = width * 2
        rows, remainder = divmod(length, stride)
        if remainder or not 1 <= rows <= height - self.scaler_offset:
            return False
        control = self.control(SCALER_REGISTERS)
        rgb565 = control & CSC_MODE_MASK == CSC_YUYV_TO_RGB565
        key = (width, height, self.scaler_offset, rows, rgb565)
        data = self.scaled_slices.get(key)
        if data is None:
            result = self.scaled_yuyv(width, height, self.scaler_offset, rows)
            if rgb565 and self.convert_yuyv:
                self.convert_yuyv(result)
            elif rgb565:
                for start in range(0, length, stride):
                    pixels = yuyv_row(bytes(result[start:start + stride]))
                    struct.pack_into(f"<{width}H", result, start, *pixels)
            data = bytes(result)
            if len(self.scaled_slices) >= 64:
                self.scaled_slices.clear()
            self.scaled_slices[key] = data
        self.cpu.mem_write(address, data)
        self.scaler_offset += rows
        self.scaled_bytes += length
        return True

    def scaled_yuyv(self, width, height, first_row, rows):
        source_width = self.ready_stride // 2
        if width == source_width and height == self.ready_height:
            start = first_row * self.ready_stride
            return bytearray(self.ready_frame[start:start + rows * self.ready_stride])

        if self.scale_yuyv:
            scaled = self.scale_yuyv(self.ready_frame, source_width, self.ready_height,
                                     width, height, first_row, rows)
            if scaled is not None:
                return scaled
        result = bytearray()
        select_bytes = scaled_row_bytes(source_width, width)
        frame = self.ready_frame
        for y in range(first_row, first_row + rows):
            start = y * self.ready_height // height * self.ready_stride
            result.extend(select_bytes(frame[start:start + self.ready_stride]))
        return result

    def line_complete(self):
        """Fill the line buffer before the firmware's block-ready callback."""
        self.line_pending = False
        if self.row % self.rows_per_buffer == 0:
            address, = struct.unpack("<I", self.cpu.mem_read(CAPTURE_REGISTERS + 4, 4))
            offset = self.row * self.stride
            length = self.rows_per_buffer * self.stride
            if image_ram(address, length):
                self.cpu.mem_write(address, self.frame[offset:offset + length])
                self.transferred += length
        self.row += 1
        if self.row == self.height:
            self.pending = True
            self.row = 0
            if (self.ready_frame is not self.frame or self.ready_stride != self.stride
                    or self.ready_height != self.height):
                self.scaled_slices.clear()
            self.ready_frame = self.frame
            self.ready_stride, self.ready_height = self.stride, self.height
            self.scaler_offset = 0

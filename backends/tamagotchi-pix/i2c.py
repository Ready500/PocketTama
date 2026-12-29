# SPDX-License-Identifier: GPL-3.0-or-later
"""Boot-time I²C controller and clock/calendar registers for the Sonix Pix."""

import struct
from datetime import datetime, timedelta


I2C_BASE = 0x40011000
RTC_TICKS_PER_SECOND = 1000
RTC_STOP = 0x20
DEFAULT_TIME = datetime(2000, 1, 1)


def bcd(value):
    return (value // 10 << 4) | (value % 10)


def decimal(value):
    return (value >> 4) * 10 + (value & 0x0f)


class ClockRegisters:
    """PCF8563-compatible time registers backed by virtual elapsed time."""

    ADDRESS = 0x51

    def __init__(self, initial_time=DEFAULT_TIME):
        self.registers = bytearray(16)
        self.registers[9:13] = bytes((0x80,) * 4)
        self.pointer = 0
        self.expect_pointer = True
        self.transfer_active = False
        self.pending_seconds = 0
        self.subseconds = 0
        self.seconds_elapsed = 0
        self.time_reads = 0
        self.time_writes = 0
        self.settings_revision = 0
        self.set_time(initial_time, (initial_time.weekday() + 1) % 7)

    def set_time(self, clock_time, weekday):
        self.registers[2:9] = bytes((
            (self.registers[2] & 0x80) | bcd(clock_time.second),
            bcd(clock_time.minute), bcd(clock_time.hour), bcd(clock_time.day), weekday,
            (self.registers[7] & 0x80) | bcd(clock_time.month), bcd(clock_time.year % 100),
        ))

    def advance(self, elapsed=1):
        seconds, minutes, hours, day, weekday, month, year = self.registers[2:9]
        try:
            previous = datetime(
                2000 + decimal(year), decimal(month & 0x1f), decimal(day & 0x3f),
                decimal(hours & 0x3f), decimal(minutes & 0x7f), decimal(seconds & 0x7f),
            )
        except ValueError:
            return
        next_time = previous + timedelta(seconds=elapsed)
        if (next_time.year // 100 - previous.year // 100) & 1:
            self.registers[7] ^= 0x80
        days = (next_time.date() - previous.date()).days
        self.set_time(next_time, ((weekday & 7) + days) % 7)
        self.seconds_elapsed += elapsed

    def restore(self, registers, elapsed):
        self.registers[:9] = registers
        if not self.registers[0] & RTC_STOP:
            self.advance(elapsed)
        self.seconds_elapsed = 0

    def tick(self, elapsed_ticks=1):
        if self.registers[0] & RTC_STOP:
            return
        seconds, self.subseconds = divmod(self.subseconds + elapsed_ticks, RTC_TICKS_PER_SECOND)
        if not seconds:
            return
        if self.transfer_active:
            self.pending_seconds += seconds
        else:
            self.advance(seconds)

    def end_transfer(self):
        self.transfer_active = False
        if self.pending_seconds:
            if not self.registers[0] & RTC_STOP:
                self.advance(self.pending_seconds)
            self.pending_seconds = 0

    def begin_write(self):
        self.expect_pointer = True

    def begin_read(self):
        self.transfer_active = True

    def write(self, value):
        if self.expect_pointer:
            self.pointer = value & 0x0f
            self.expect_pointer = False
            return
        if self.pointer == 0 and value & RTC_STOP:
            self.subseconds = 0
            self.pending_seconds = 0
        if 2 <= self.pointer <= 8:
            self.transfer_active = True
            self.time_writes += 1
            if self.registers[self.pointer] != value:
                self.settings_revision += 1
        elif self.pointer == 0 and (self.registers[0] ^ value) & RTC_STOP:
            self.transfer_active = True
            self.settings_revision += 1
        self.registers[self.pointer] = value
        self.pointer = (self.pointer + 1) & 0x0f

    def read(self):
        value = self.registers[self.pointer]
        if 2 <= self.pointer <= 8:
            self.time_reads += 1
        self.pointer = (self.pointer + 1) & 0x0f
        return value


def map_i2c(cpu, read_hook, write_hook, initial_time=DEFAULT_TIME, gate=None):
    clock = ClockRegisters(initial_time)
    map_controller(cpu, read_hook, write_hook, I2C_BASE, clock, gate)
    return clock


def map_controller(cpu, read_hook, write_hook, base, device, gate=None):
    """Model the polled Sonix I²C controller with one attached device."""
    cpu.mem_map(base, 0x1000)
    awaiting_address = False
    selected = False
    reading = False
    command_mask = 0x36

    def write(core, _access, address, size, value, _data):
        nonlocal awaiting_address, selected, reading
        if size != 4:
            return
        if address == base:
            if value & 0x20:  # START
                device.end_transfer()
                awaiting_address = True
                selected = False
                status = 0x30
            elif value & 0x10:  # STOP
                device.end_transfer()
                awaiting_address = selected = False
                status = 0x20
            elif value & 6 and selected and reading:
                status = 0x21
                core.mem_write(base + 12, struct.pack("<I", device.read()))
            else:
                return
        elif address == base + 8:
            byte = value & 0xff
            if awaiting_address:
                awaiting_address = False
                selected = byte >> 1 == device.ADDRESS
                reading = bool(byte & 1)
                if selected:
                    if reading:
                        device.begin_read()
                    else:
                        device.begin_write()
                status = 0x22 if selected else 0x24
            elif selected and not reading:
                device.write(byte)
                status = 0x22
            else:
                status = 0x24
        else:
            return
        core.mem_write(base + 4, struct.pack("<I", status))

    def read_control(core, _access, address, size, _value, _data):
        if size == 4:
            value = struct.unpack("<I", core.mem_read(address, 4))[0]
            core.mem_write(address, struct.pack("<I", value & ~command_mask))

    if gate is None or not gate.install_i2c_read(cpu, read_hook, base):
        cpu.hook_add(read_hook, read_control, begin=base, end=base + 3)
    def event(kind, byte):
        if kind == 0:
            device.end_transfer()
        elif kind == 1:
            return device.read()
        elif kind == 2:
            device.begin_read()
        elif kind == 3:
            device.begin_write()
        else:
            device.write(byte)
        return 0

    if device is None or gate is None or not gate.install_port(
            cpu, write_hook, "pix_i2c_write", base, 12, event, device.ADDRESS):
        cpu.hook_add(write_hook, write, begin=base, end=base + 11)

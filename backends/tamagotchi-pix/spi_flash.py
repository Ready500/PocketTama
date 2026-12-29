# SPDX-License-Identifier: GPL-3.0-or-later
"""SPI NOR operations for the Pix game save and guest-erased sectors."""

import struct


SPI_BASE = 0x40022000
SPI_CONTROL = SPI_BASE + 4
SECTOR_SIZE = 0x1000
SAVE_SIZE = 2 * SECTOR_SIZE
SPI_ERASE_SECTOR = 0x0400
SPI_COMMAND_WRITE = 0x0800
SPI_CONFIG_WRITE = 0x1000
SPI_STATUS_READ = 0x4000


class SaveFlash:
    def __init__(self, cpu, read_hook, write_hook, writable, flash_base, flash_size,
                 xip_save_start, xip_flash_start=None, xip_data=None):
        self.cpu = cpu
        self.flash_base = flash_base
        self.xip_flash_start = flash_base if xip_flash_start is None else xip_flash_start
        self.save_start = flash_base + flash_size - SAVE_SIZE
        self.flash_end = flash_base + flash_size
        self.xip_save_start = xip_save_start
        self.xip_data = xip_data
        self.pending_program = []
        self.mirror_sectors = set()
        self.dirty = set()
        self.open_sectors = set()
        self.request_check = None
        self.erases = 0
        self.writes = 0
        cpu.mem_map(SPI_BASE, 0x1000)
        cpu.mem_protect(flash_base, flash_size, writable)
        cpu.hook_add(read_hook, self.read_control, begin=SPI_CONTROL, end=SPI_CONTROL + 3)
        cpu.hook_add(write_hook, self.program, begin=flash_base, end=self.flash_end - 1)
        cpu.hook_add(read_hook, self.read_save_alias, begin=self.xip_save_start,
                     end=self.xip_save_start + SAVE_SIZE - 1)

    def read_save_alias(self, cpu, _access, _address, _size, _value, _data):
        self.sync_save_alias()

    def sync_save_alias(self):
        for sector in self.mirror_sectors:
            self.write_alias(sector, self.cpu.mem_read(sector, SECTOR_SIZE))
        self.mirror_sectors.clear()

    def write_bytes(self, address, data):
        self.cpu.mem_write(address, data)
        self.write_alias(address, data)

    def write_alias(self, address, data):
        if self.xip_data is None:
            self.cpu.mem_write(self.xip_save_start + address - self.save_start, bytes(data))
        else:
            offset = address - self.xip_flash_start
            self.xip_data[offset:offset + len(data)] = data

    def open_sector(self, address):
        if address < self.save_start:
            self.open_sectors.add(address)

    def read_control(self, cpu, _access, address, size, _value, _data):
        if size != 4:
            return
        control, high, low = struct.unpack("<III", cpu.mem_read(address, 12))
        if control & SPI_ERASE_SECTOR:
            # The firmware writes a split halfword address.
            target = (((high & 0xffff) << 16) | (low & 0xffff)) << 1
            target &= ~(SECTOR_SIZE - 1)
            # Ignore out-of-range erases but still acknowledge the command.
            if self.xip_flash_start <= target < self.flash_end:
                self.open_sector(target)
                self.write_bytes(target, b"\xff" * SECTOR_SIZE)
                if target < self.save_start:
                    self.dirty.add(target)
                self.erases += 1
        if control & SPI_STATUS_READ:
            cpu.mem_write(SPI_BASE + 0x14, bytes(4))  # Synchronous completion, WIP clear.
        completed = SPI_ERASE_SECTOR | SPI_COMMAND_WRITE | SPI_CONFIG_WRITE | SPI_STATUS_READ
        if control & completed:
            cpu.mem_write(address, struct.pack("<I", control & ~completed))

    def program(self, cpu, _access, address, size, value, _data):
        if address + size > self.flash_end:
            return
        sector = address & ~(SECTOR_SIZE - 1)
        # An unaligned store can span sectors with different write permissions.
        first = sector + SECTOR_SIZE - address
        if size > first:
            self.program(cpu, _access, address, first, value, _data)
            self.program(cpu, _access, address + first, size - first, value >> (8 * first), _data)
            return
        previous = cpu.mem_read(address, size)
        if address < self.save_start and sector not in self.open_sectors:
            self.pending_program.append((address, bytes(previous)))
            if self.request_check is not None:
                self.request_check()
            return
        mask = (1 << (size * 8)) - 1
        data = value & mask
        programmed = int.from_bytes(previous, "little") & data
        # The guest write itself is sufficient when it only clears NOR bits.
        if address >= self.save_start and programmed == data:
            self.mirror_sectors.add(sector)
        else:
            # The CPU calls the hook before storing the guest value.
            self.pending_program.append((address, programmed.to_bytes(size, "little")))
            if address < self.save_start:
                self.dirty.add(sector)
            if self.request_check is not None:
                self.request_check()
        self.writes += 1

    def finish_program(self):
        for address, data in self.pending_program:
            if address >= self.xip_flash_start:
                self.write_bytes(address, data)
            else:
                self.cpu.mem_write(address, data)
        self.pending_program.clear()

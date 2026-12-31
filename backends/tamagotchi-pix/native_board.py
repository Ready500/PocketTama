# SPDX-License-Identifier: GPL-3.0-or-later
"""CPU lifetime, host I/O and controls for the Pix C board."""
import ctypes as c
from pix_cpu import HOOK_MEM_READ, HOOK_MEM_WRITE, PROT_ALL, CpuError
from pix_cpu import hook_id, lib

Callback = c.CFUNCTYPE(c.c_int64, c.c_int, c.c_uint64, c.c_void_p, c.c_uint)


class NativeBoard:
    def __init__(self, cpu, gate, sram, external, rtc, nor, *settings):
        self.cpu, self.gate, self.lib = cpu, gate, gate.library
        self.vram = c.create_string_buffer(0x7000)
        cpu.mem_map_ptr(0x40051000, len(self.vram), PROT_ALL, c.addressof(self.vram))
        for base in (0x40020000, 0x4003a000, 0x40010000, 0x40011000, 0x40022000,
                     0x40025000, 0x40026000, 0x40027000, 0x40028000):
            cpu.mem_map(base, 4096)
        self.state = c.create_string_buffer(self.lib.pix_board_size())
        self.callback = Callback(self.dispatch)
        config = (c.c_uint64 * len(settings))(*settings)
        self.lib.pix_board_init(self.state, c.byref(gate), cpu._handle, self.callback,
                                sram, external, self.vram, config, c.byref(rtc), c.byref(nor))
        for base, size in [(0x40022004, 4), (0x60000000, 0x800000),
                           (0x40010000, 12), (0x40011000, 12),
                           *((a+i, 4) for a in (0x40027000, 0x40028000) for i in (0, 16, 264, 280)),
                           (0xe000e010, 12), (0xe000e400, 64), (0xe000ed18, 12),
                           (0x40003000, 4), (0x40006000, 56), (0x4003a004, 4),
                           (0x40020008, 4), (0x40020018, 4),
                           *((0xe000e100 + 128*i, 8) for i in range(4)),
                           *((0x40050000 + i, 4) for i in (0, 84, 176, 180, 192))]:
            h = hook_id()
            status = lib.pix_hook_add(cpu._handle, c.byref(h),
                                       HOOK_MEM_WRITE if base == 0x60000000 else HOOK_MEM_READ | HOOK_MEM_WRITE,
                                       self.lib.pix_board_io, self.state, base, base+size-1)
            if status:
                raise CpuError(status)

    def bind_assets(self, flash, party):
        from pix_cpu import HOOK_CODE
        from feed_assets import ASSET_LOOKUP
        lookup = 0x24ea if party else ASSET_LOOKUP
        self.flash = flash
        self.bank = None
        h = hook_id()
        status = lib.pix_hook_add(self.cpu._handle, c.byref(h), HOOK_CODE,
                                   self.lib.pix_asset_lookup, self.state, lookup, lookup)
        if status:
            raise CpuError(status)

    def supply_assets(self, dst):
        import struct
        from feed_assets import food_graphics, FOOD_ASSET_BASE
        if self.bank is None:
            blob = food_graphics(self.flash)
            offsets = struct.unpack_from('<4I', blob)
            if any(not 16 <= offset < len(blob) for offset in offsets):
                raise ValueError('Invalid Pix food graphics section')
            self.cpu.mem_map(FOOD_ASSET_BASE, (len(blob) + 4095) & ~4095)
            self.cpu.mem_write(FOOD_ASSET_BASE, bytes(blob))
            self.bank = struct.pack('<4I', *(FOOD_ASSET_BASE+n for n in reversed(offsets)))
        c.memmove(dst, self.bank, 16)
        return 1

    def snapshot(self, *_):
        self.lib.pix_board_snapshot(self.state)

    def dispatch(self, *args):
        try:
            if args[0] == 12:
                return self.supply_assets(args[2])
            return self.event(*args) or 0
        except BaseException as exc:
            self.cpu._hook_exception = exc
            self.cpu.emu_stop()
            return -1

    def run(self, entry, event):
        self.event = event
        self.cpu._hook_exception = None
        try:
            status = self.lib.pix_board_run(self.state, entry)
            if self.cpu._hook_exception:
                raise self.cpu._hook_exception
            if status < 0:
                self.cpu.check(-status)
        finally:
            self.event = None

class Clock(c.Structure):
    _fields_ = [('registers', c.c_uint8 * 16), ('transfer_active', c.c_uint32),
                ('settings_revision', c.c_uint32), ('subseconds', c.c_uint32),
                ('pending', c.c_uint32)]

    def restore(self, registers, elapsed):
        from i2c import ClockRegisters
        source = ClockRegisters()
        source.restore(registers, elapsed)
        self.registers[:] = source.registers

    def tick(self, elapsed):
        self.lib.pix_calendar(c.byref(self), c.c_uint64(elapsed))

    def end_transfer(self):
        self.transfer_active = 0
        self.tick(0)


class Nor(c.Structure):
    _fields_ = [('alias', c.c_void_p), ('opened', c.c_uint8 * 2048),
                ('changed', c.c_uint8 * 2048), ('start', c.c_uint32),
                ('erases', c.c_uint32), ('writes', c.c_uint32),
                ('used', c.c_uint32), ('pending', c.c_uint64 * 256)]
    flash_end = 0x60800000
    save_start = flash_end - 8192
    mirror_sectors = False
    pending_program = False

    def __init__(self, cpu, xip, offset):
        super().__init__()
        self.cpu = cpu
        self.start = 0x60000000 + offset
        self.alias = c.addressof(xip)
        cpu.mem_protect(0x60000000, 0x800000, 3)

    def write_bytes(self, address, data):
        if not self.start <= address <= self.flash_end - len(data):
            raise ValueError('Invalid flash sector')
        self.cpu.mem_write(address, bytes(data))
        c.memmove(self.alias + address - self.start, bytes(data), len(data))

    def open_sector(self, address):
        self.opened[(address - 0x60000000) // 4096] = 1

    @property
    def open_sectors(self):
        return [0x60000000 + i*4096 for i, flag in enumerate(self.opened) if flag]

    @property
    def dirty(self):
        return [0x60000000 + i*4096 for i, flag in enumerate(self.changed) if flag]


class ImageHost:
    def __init__(self, lib, cpu, ranges, find_header, source, window):
        self.lib = lib
        self.cpu, self.ranges, self.find_header = cpu, ranges, find_header
        self.source, self.window = source, window
        self.headers = [b'', b'']
        self.results = [None, None]

    def event(self, kind, arg, data, length):
        from jpeg_stream import preceding_header, jpeg_end
        if kind == 6:
            self.window.set_camera_active(bool(arg))
        elif kind == 7:
            frame = self.source(arg, length // (2*arg))
            if len(frame) != length:
                raise ValueError('Invalid camera frame length')
            c.memmove(data, bytes(frame), length)
        elif kind == 8:
            self.headers[arg] = b''
            self.results[arg] = None
        elif kind == 9:
            idx = int(bool(data))
            if idx and c.string_at(data, min(length, 2)) == b'\xff\xd8':
                return 0
            if not self.headers[idx]:
                header = preceding_header(self.cpu, self.ranges, arg)
                if idx and not header:
                    header = self.find_header(c.string_at(data, length))
                # RAM and stored photo headers are bytearrays. Keep the assembled
                # JPEG compatible with Sailfish's ctypes c_char_p input.
                self.headers[idx] = bytes(header or b'')
            return bool(self.headers[idx])
        elif kind == 10:
            payload = c.string_at(data, length)
            if arg:
                from camera_image import decode_jpeg_yuyv
                stream = self.headers[arg] + payload
                end = jpeg_end(stream)
                if end is None:
                    return -1
                frame = decode_jpeg_yuyv(stream[:end])
                result = frame[0] if frame else b''
            else:
                header = bytes(self.headers[arg])
                output = self.results[arg] = c.create_string_buffer(2 * 1024 * 1024)
                return self.lib.pix_encode(c.c_void_p(data), length, header, len(header),
                                           output, len(output))
            self.results[arg] = c.create_string_buffer(bytes(result))
            return len(result)
        elif kind == 11:
            return c.addressof(self.results[arg])


class Suspension:
    """One-use, local native state. Never import it as a game save."""
    regions = [(0, 65536), (0x18000000, 262144), (0x30000000, 8388608),
               (0x40018000, 20480), (0x40008000, 8192), (0x40051000, 28672),
               (0xe000e000, 4096), (0x45000000, 4096)] + [
        (0x40000000 + off, 4096) for off in
        (0x3000, 0x6000, 0x50000, 0x20000, 0x3a000, 0x10000, 0x11000,
         0x22000, 0x25000, 0x26000, 0x27000, 0x28000)]

    def __init__(self, board, store):
        import struct
        import pix_cpu as arm
        self.board, self.store = board, store
        self.path = store.path.with_name(store.path.name + '.resume')
        names = ['R%d' % i for i in range(13)] + [
            'LR', 'PRIMASK', 'FAULTMASK', 'BASEPRI', 'XPSR', 'CONTROL', 'MSP', 'PSP', 'SP', 'PC']
        self.regs = [getattr(arm, 'REG_' + name) for name in names]
        self.layout = struct.Struct('<' + 'I'*len(names))
        self.size = board.lib.pix_suspend_size()
        self.total = self.size + self.layout.size + sum(n for _, n in self.regions)

    def digest(self, data):
        import hashlib
        import hmac
        key = self.path.with_name(self.path.name + '.key').read_bytes()
        if len(key) != 32:
            raise OSError('Invalid local suspend key')
        h = hmac.new(key, b'PixSuspend123' + self.store.identity, hashlib.sha256)
        for file in (self.store.path, self.store.flash_path, self.store.rtc_path):
            h.update(hashlib.sha256(file.read_bytes() if file.exists() else b'').digest())
        h.update(data)
        return h.digest()

    def save(self):
        import zlib
        b = self.board
        state = c.create_string_buffer(self.size)
        if not b.lib.pix_suspend(b.state, state):
            return
        data = bytearray(state.raw)
        data.extend(self.layout.pack(*(b.cpu.reg_read(r) for r in self.regs)))
        for addr, length in self.regions:
            data.extend(b.cpu.mem_read(addr, length))
        import os
        key = self.path.with_name(self.path.name + '.key')
        if not key.exists():
            self.store.write_atomic(key, os.urandom(32))
        self.store.write_atomic(self.path, self.digest(data) + zlib.compress(data, 1))

    def restore(self, window, clocks):
        import zlib
        try:
            with self.path.open('rb') as stream:
                expected = stream.read(32)
                decoder = zlib.decompressobj()
                data = decoder.decompress(stream.read(self.total + 65536), self.total + 1)
            if not decoder.eof or len(data) != self.total or self.digest(data) != expected:
                return
            self.path.unlink()
        except (OSError, zlib.error):
            return
        b = self.board
        values = self.layout.unpack_from(data, self.size)
        off = self.size + self.layout.size
        for addr, length in self.regions:
            b.cpu.mem_write(addr, data[off:off+length])
            off += length
        for reg, value in zip(self.regs, values):
            b.cpu.reg_write(reg, value)
        b.lib.pix_resume.restype = c.c_uint64
        tick = b.lib.pix_resume(b.state, data)
        clocks.board_ticks = window.clock_ticks = window.emulated_ticks = tick
        window.clock_ready_at = tick if window.deferred_ticks else None
        return values[-1] | 1

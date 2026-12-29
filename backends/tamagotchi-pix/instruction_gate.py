# SPDX-License-Identifier: GPL-3.0-or-later
"""Pix CPU instruction gate and board callbacks."""

import ctypes
import sys
from pathlib import Path


_Service = ctypes.CFUNCTYPE(None)
_PortEvent = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_uint, ctypes.c_uint)


class RegisterPort(ctypes.Structure):
    _fields_ = [("write", ctypes.c_void_p), ("event", _PortEvent),
                ("base", ctypes.c_uint32), ("device", ctypes.c_uint32),
                ("awaiting", ctypes.c_uint32), ("selected", ctypes.c_uint32),
                ("reading", ctypes.c_uint32),
                ("gate", ctypes.c_void_p), ("pc", ctypes.c_int), ("lr", ctypes.c_int),
                ("display_passes", ctypes.c_uint64)]


_Interrupt = ctypes.CFUNCTYPE(None, ctypes.c_int32)
_FastPath = ctypes.CFUNCTYPE(None, ctypes.c_uint64)
_LcdTransfer = ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.c_uint32)


class LcdWriteApi(ctypes.Structure):
    _fields_ = [("read", ctypes.c_void_p), ("transfer", _LcdTransfer),
                ("data_address", ctypes.c_uint64)]
NO_DEADLINE = (1 << 64) - 1


class MemoryApi(ctypes.Structure):
    _fields_ = [("read", ctypes.c_void_p), ("write", ctypes.c_void_p)]


class ExceptionApi(ctypes.Structure):
    _fields_ = [
        ("read_reg", ctypes.c_void_p),
        ("write_reg", ctypes.c_void_p),
        ("read_mem", ctypes.c_void_p),
        ("write_mem", ctypes.c_void_p),
        ("frame_regs", ctypes.c_int * 8),
        ("control", ctypes.c_int),
        ("msp", ctypes.c_int),
        ("psp", ctypes.c_int),
    ]


class InterruptApi(ctypes.Structure):
    _fields_ = [("gate", ctypes.c_void_p), ("frame", ctypes.POINTER(ExceptionApi)),
                ("fallback", _Interrupt)]


class InstructionGate(ctypes.Structure):
    _fields_ = [
        ("executed", ctypes.c_uint64),
        ("deadline", ctypes.c_uint64),
        ("force", ctypes.c_uint32),
        ("poll_window", ctypes.c_uint32),
        ("service", _Service),
        ("read_register", ctypes.c_void_p),
        ("xpsr", ctypes.c_int),
        ("primask", ctypes.c_int),
        ("faultmask", ctypes.c_int),
        ("basepri", ctypes.c_int),
        ("highest_priority", ctypes.c_uint32),
        ("fast_path", _FastPath),
        ("read_memory", ctypes.c_void_p),
        ("write_memory", ctypes.c_void_p),
        ("pending_status", ctypes.c_uint32),
        ("exception_active", ctypes.c_uint32),
        ("write_register", ctypes.c_void_p),
        ("r0", ctypes.c_int),
        ("run", ctypes.c_void_p),
        ("stop", ctypes.c_void_p),
        ("native_returns", ctypes.c_uint64),
        ("buttons", ctypes.c_uint32),
        ("shutter_idle", ctypes.c_uint32),
        ("touch_reads", ctypes.c_uint32),
        ("sole_irq", ctypes.c_uint32),
        ("pend_dispatch", ctypes.c_uint32),
        ("pend_priority", ctypes.c_uint32),
        ("isolated_tick", ctypes.c_uint32),
        ("tick_priority", ctypes.c_uint32),
        ("tick_taken", ctypes.c_uint32),
        ("isolated_board", ctypes.c_uint32),
        ("service_board", _Service),
        ("live_pads", ctypes.POINTER(ctypes.c_uint32)),
        ("party_idle", ctypes.c_uint32), ("board", ctypes.c_void_p),
    ]

    def pad_writer(self):
        if not hasattr(self.library, "pix_set_live_pads"):
            return None
        # Keep the GIL through the store so a reset cannot reorder a release.
        store = ctypes.PYFUNCTYPE(None, ctypes.POINTER(ctypes.c_uint32), ctypes.c_uint32)(
            ("pix_set_live_pads", self.library))
        pads = ctypes.pointer(ctypes.c_uint32())
        self.live_pads = pads
        return lambda mask: store(pads, mask)

    @classmethod
    def install(cls, cpu, hook_type, callback, poll_window):
        suffix = ".dll" if sys.platform == "win32" else ".so"
        library = Path(__file__).with_name("pix_instruction_gate" + suffix)
        if not library.is_file():
            return None

        from pix_cpu import hook_id, lib
        from pix_cpu import CpuError
        from pix_cpu import (
            REG_BASEPRI, REG_FAULTMASK, REG_PRIMASK, REG_XPSR,
        )

        def service():
            try:
                gate.on_service(cpu, 0, 0, None)
            except Exception as error:
                cpu._hook_exception = error
                cpu.emu_stop()

        gate = cls(
            0, NO_DEADLINE, 0, poll_window, _Service(service),
            ctypes.cast(lib.pix_reg_read, ctypes.c_void_p),
            REG_XPSR, REG_PRIMASK, REG_FAULTMASK, REG_BASEPRI, 0,
        )
        gate.on_service = callback
        gate.read_memory = ctypes.cast(lib.pix_mem_read, ctypes.c_void_p)
        gate.write_memory = ctypes.cast(lib.pix_mem_write, ctypes.c_void_p)
        from pix_cpu import REG_R0
        gate.write_register = ctypes.cast(lib.pix_reg_write, ctypes.c_void_p)
        gate.r0 = REG_R0
        gate.library = ctypes.CDLL(str(library))
        import os
        hook, context = gate.library.pix_instruction_hook, ctypes.byref(gate)
        if os.getenv("PIX_CPU_PROFILE") == "1":
            class Profile(ctypes.Structure):
                _fields_ = [("gate", ctypes.c_void_p), ("idle", ctypes.c_uint64),
                            ("helpers", ctypes.c_uint64), ("other", ctypes.c_uint64),
                            ("vectors", ctypes.c_uint64 * 80), ("pc", ctypes.c_uint64 * 0x48000),
                            ("last_ns", ctypes.c_uint64), ("prev_pc", ctypes.c_uint64),
                            ("prev_vector", ctypes.c_uint64), ("vector_ns", ctypes.c_uint64 * 80),
                            ("pc_ns", ctypes.c_uint64 * 0x48000), ("entries", ctypes.c_uint64 * 80),
                            ("deadline_ns", ctypes.c_uint64), ("deadline_calls", ctypes.c_uint64),
                            ("idle_deadline_ns", ctypes.c_uint64), ("idle_deadline_calls", ctypes.c_uint64)]
            gate.profile = Profile(ctypes.addressof(gate))
            hook, context = gate.library.pix_profile_hook_v2, ctypes.byref(gate.profile)
        handle = hook_id()
        status = lib.pix_hook_add(
            cpu._handle, ctypes.byref(handle), hook_type,
            hook, context, 1, 0,
        )
        if status:
            raise CpuError(status)
        return gate

    def profile_report(self):
        import heapq
        p = self.profile
        counts = ((count, i*2 if i < 0x8000 else 0x10000000+(i-0x8000)*2)
                  for i, count in enumerate(p.pc) if count)
        times = ((ns, i*2 if i < 0x8000 else 0x10000000+(i-0x8000)*2)
                 for i, ns in enumerate(p.pc_ns) if ns)
        return dict(deadline_ns=p.deadline_ns, deadline_calls=p.deadline_calls,
                    idle_deadline_ns=p.idle_deadline_ns, idle_deadline_calls=p.idle_deadline_calls,
                    vector_ns={i:n for i,n in enumerate(p.vector_ns) if n},
                    vector_runs={i:n for i,n in enumerate(p.entries) if n},
                    hot_ns={hex(pc):n for n,pc in heapq.nlargest(64, times)},
                    idle=p.idle, helpers=p.helpers, other=p.other,
                    vectors={i:n for i,n in enumerate(p.vectors) if n},
                    hot={hex(pc):n for n,pc in heapq.nlargest(64, counts)})

    def install_board_service(self, cpu, callback):
        def service():
            try:
                callback()
            except Exception as error:
                cpu._hook_exception = error
                cpu.emu_stop()
        self.service_board = _Service(service)

    def install_port(self, cpu, hook, name, base, size, event, device=0):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib
        callback = getattr(self.library, name, None)
        if callback is None:
            return False

        def dispatch(kind, byte):
            try:
                return event(kind, byte)
            except Exception as error:
                cpu._hook_exception = error
                cpu.emu_stop()
                return -1

        port = RegisterPort(self.write_memory, _PortEvent(dispatch), base, device)
        if name == "pix_display_status" and hasattr(self.library, "pix_display_poll"):
            from pix_cpu import REG_PC, REG_LR
            port.gate = ctypes.addressof(self)
            port.pc, port.lr = REG_PC, REG_LR
            self.display_port = port
            callback = self.library.pix_display_poll
        handle = hook_id()
        status = lib.pix_hook_add(cpu._handle, ctypes.byref(handle), hook, callback,
                                  ctypes.byref(port), base, base + size - 1)
        if status:
            raise CpuError(status)
        self.__dict__.setdefault("_ports", []).append(port)
        return True

    def install_i2c_read(self, cpu, read_hook, base):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib
        callback = getattr(self.library, "pix_i2c_read", None)
        if callback is None:
            return False
        handle = hook_id()
        status = lib.pix_hook_add(cpu._handle, ctypes.byref(handle), read_hook, callback,
                                  ctypes.byref(self), base, base + 3)
        if status:
            raise CpuError(status)
        return True

    def install_inputs(self, cpu, read_hook, alias, length, idle):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib
        from touch import SHUTTER_STATUS, SHUTTER_RELEASED
        if not hasattr(self.library, "pix_gpio_read"):
            return False
        self.shutter_idle = idle & SHUTTER_RELEASED
        status = lib.pix_mmio_map(cpu._handle, alias, length, self.library.pix_gpio_read,
                                   ctypes.byref(self), self.library.pix_gpio_write, ctypes.byref(self))
        if status:
            raise CpuError(status)
        handle = hook_id()
        status = lib.pix_hook_add(cpu._handle, ctypes.byref(handle), read_hook,
                                   self.library.pix_shutter_read, ctypes.byref(self),
                                   SHUTTER_STATUS, SHUTTER_STATUS + 3)
        if status:
            raise CpuError(status)
        return True

    def camera_scaler(self):
        scale = getattr(self.library, "pix_scale_yuyv", None)
        if scale is None:
            return None
        scale.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p] + [ctypes.c_uint] * 6
        scale.restype = ctypes.c_int

        def resize(frame, sw, sh, width, height, first, rows):
            if not isinstance(frame, bytes) or not (0 < width <= 4096 and 0 < rows <= 4096):
                return None
            data = bytearray(width * rows * 2)
            target = ctypes.byref(ctypes.c_ubyte.from_buffer(data))
            if scale(frame, len(frame), target, sw, sh, width, height, first, rows):
                return data
            return None

        return resize

    def camera_converter(self):
        convert = getattr(self.library, "pix_yuyv565", None)
        if convert is None:
            return None
        convert.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        convert.restype = None

        def in_place(data):
            convert(ctypes.byref(ctypes.c_ubyte.from_buffer(data)), len(data))

        return in_place

    def scanout_validator(self, cpu=None):
        compare = getattr(self.library, "pix_scanout_unchanged", None)
        if compare is None:
            return None

        class Region(ctypes.Structure):
            _fields_ = [("live", ctypes.c_void_p), ("saved", ctypes.c_char_p),
                        ("length", ctypes.c_size_t)]

        compare.argtypes = [ctypes.POINTER(Region), ctypes.c_size_t]
        compare.restype = ctypes.c_int
        combined = getattr(self.library, "pix_scanout_matches", None) if cpu is not None else None
        if combined is not None:
            combined.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_char_p,
                                 ctypes.POINTER(Region), ctypes.c_size_t]
            combined.restype = ctypes.c_int

        def prepare(reads, banks):
            # Keep owners and immutable snapshot bytes alive for the entire
            # comparison plan. Registers and unmapped data stay with the CPU.
            mapped = [(base, ctypes.addressof(data), ctypes.sizeof(data))
                      for base, data in banks if isinstance(data, ctypes.Array)]
            regions, other = [], []
            registers = None
            for (addr, size), saved in reads.items():
                if combined and addr == 0x40050000 and size == len(saved) == 244:
                    registers = bytes(saved)
                    continue
                for base, pointer, length in mapped:
                    if (base <= addr <= base + length - size and isinstance(saved, bytes)
                            and len(saved) == size):
                        regions.append((pointer + (addr - base), saved, size))
                        break
                else:
                    other.append((addr, size, saved))
            table = (Region * len(regions))(*regions)
            table.owners = banks

            def matches(snapshot):
                for addr, size, saved in other:
                    if snapshot(addr, size) != saved:
                        return False
                if registers is not None:
                    return bool(combined(cpu._handle, ctypes.byref(self), registers, table, len(table)))
                return bool(compare(table, len(table)))
            return matches
        return prepare

    def compositor(self):
        from array import array
        compose = getattr(self.library, "pix_compose", None)
        if compose is None:
            return None
        compose.argtypes = [ctypes.c_void_p] * 3 + [ctypes.c_uint, ctypes.c_uint,
                                                  ctypes.c_char_p, ctypes.c_size_t]
        compose.restype = ctypes.c_int
        count = 128 * 128
        output = array("H", [0]) * count
        raw = (ctypes.c_uint16 * count)()
        sprite = (ctypes.c_uint8 * count)()

        def render(base, alpha, runs):
            if not compose(output.buffer_info()[0], raw, sprite, base, alpha, runs, len(runs)):
                raise ValueError("Invalid PPU run")
            return output.tolist()
        active = getattr(self.library, "pix_active_sprites", None)
        if active is not None:
            active.argtypes = [ctypes.c_char_p, ctypes.c_void_p]
            active.restype = ctypes.c_uint
            packed = ctypes.create_string_buffer(256 * 8)

            def active_sprites(table):
                if len(table) != 256 * 8:
                    return table
                size = active(bytes(table), packed)
                return packed[:size]

            render.active_sprites = active_sprites
        draw = getattr(self.library, "pix_sprite_runs", None)
        if draw is not None:
            draw.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p,
                             ctypes.c_int, ctypes.c_int] + [ctypes.c_uint] * 4
            draw.restype = ctypes.c_uint
            scratch = ctypes.create_string_buffer(6 * count)
            affine = getattr(self.library, "pix_affine_runs", None)
            if affine is not None:
                affine.argtypes = draw.argtypes + [ctypes.POINTER(ctypes.c_int32), ctypes.c_int]
                affine.restype = ctypes.c_uint

            def sprite_runs(data, palette, x, y, w, h, bits, attr, matrix=None, scale=1):
                if (bits not in (2, 4, 8) or not 8 <= w <= 256 or not 8 <= h <= 256
                        or w % 8 or h % 8 or len(data) != w*h*bits//8
                        or len(palette) != 2 << bits or scale not in (1, 2, 4, 8)
                        or not (-w*scale < x < 128 and -h*scale < y < 128)):
                    return None
                if matrix is not None:
                    if affine is None:
                        return None
                    return scratch[:affine(scratch, data, palette, x, y, w, h, bits, attr,
                                           (ctypes.c_int32 * 6)(*matrix), scale)]
                size = draw(scratch, data, palette, x, y, w, h, bits, attr)
                return scratch[:size]

            render.sprite_runs = sprite_runs
        return render

    def brightness_filter(self):
        from array import array
        adjust = getattr(self.library, "pix_brightness", None)
        if adjust is None:
            return None
        adjust.argtypes = [ctypes.c_void_p] + [ctypes.c_uint32] * 5
        adjust.restype = None

        def render(frame, control, left, top, right, bottom):
            pixels = array("H", frame)
            if len(pixels) != 128 * 128 or pixels.itemsize != 2:
                raise ValueError("Expected a 128x128 RGB565 frame")
            adjust(pixels.buffer_info()[0], control, left, top, right, bottom)
            return pixels.tolist()
        return render

    def rgb_converter(self, count, fallback):
        import struct
        convert = getattr(self.library, "pix_rgb888", None)
        if convert is None:
            return fallback
        convert.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int]
        convert.restype = None
        pack = struct.Struct(f"={count}H").pack
        output = ctypes.create_string_buffer(3 * count)

        def render(pixels, bgr):
            convert(pack(*pixels), output, count, bool(bgr))
            return output.raw

        return render

    def word_reader(self, cpu):
        """Read a 32-bit ARM register without repeated register-type lookup."""
        from pix_cpu import CpuError
        from pix_cpu import lib

        word = ctypes.c_uint32()
        pointer = ctypes.byref(word)
        handle = cpu._handle
        read = lib.pix_reg_read

        def read_word(register):
            status = read(handle, register, pointer)
            if status:
                raise CpuError(status)
            return word.value

        return read_word

    def interrupt_mask_reader(self, cpu):
        check = getattr(self.library, "pix_interrupts_unmasked", None)
        if check is None:
            return None
        check.argtypes = (ctypes.c_void_p, ctypes.c_void_p)
        check.restype = ctypes.c_int
        handle = cpu._handle
        gate = ctypes.byref(self)

        def unmasked(_priority):
            return check(handle, gate)

        return unmasked

    def install_icsr_read(self, cpu, read_hook, write=False):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib

        callback = getattr(self.library, "pix_icsr_write" if write else "pix_icsr_read", None)
        if callback is None:
            return False
        handle = hook_id()
        status = lib.pix_hook_add(cpu._handle, ctypes.byref(handle), read_hook, callback,
                                  ctypes.byref(self), 0xe000ed04, 0xe000ed07)
        if status:
            raise CpuError(status)
        return True

    def install_fast_paths(self, cpu, paths):
        def execute(address):
            try:
                # Older gates also notify on guest copy and CRC instructions.
                callback = paths.get(address)
                if callback is not None:
                    callback(cpu, address, 2, None)
            except Exception as error:
                cpu._hook_exception = error
                cpu.emu_stop()

        self.fast_path = _FastPath(execute)

    def exception_handlers(self, frame_registers):
        from pix_cpu import CpuError
        from pix_cpu import REG_CONTROL, REG_MSP, REG_PSP
        from pix_cpu import lib

        entry = getattr(self.library, "pix_exception_entry", None)
        if entry is None:
            return None
        restore = self.library.pix_exception_return
        arguments = (ctypes.c_void_p, ctypes.POINTER(ExceptionApi), ctypes.c_int)
        entry.argtypes = restore.argtypes = arguments
        entry.restype = restore.restype = ctypes.c_int
        api = ExceptionApi(
            *(ctypes.cast(fn, ctypes.c_void_p) for fn in (
                lib.pix_reg_read, lib.pix_reg_write, lib.pix_mem_read, lib.pix_mem_write,
            )),
            (ctypes.c_int * 8)(*frame_registers),
            REG_CONTROL, REG_MSP, REG_PSP,
        )

        self.exception_api = api

        def wrap(function):
            def invoke(cpu, value):
                result = function(cpu._handle, ctypes.byref(api), value)
                if result < 0:
                    cpu.check(-result)
                return bool(result)
            return invoke

        return wrap(entry), wrap(restore)

    def runner(self, cpu, native_pending=False):
        from pix_cpu import CpuError
        from pix_cpu import lib
        run = getattr(self.library, "pix_run_until_irq", None)
        if run is None or not hasattr(self, "exception_api"):
            return None

        class RunApi(ctypes.Structure):
            _fields_ = [("start", ctypes.c_void_p), ("frame", ctypes.POINTER(ExceptionApi)),
                        ("vector", ctypes.c_uint32), ("handler", ctypes.c_uint32),
                        ("active", ctypes.c_void_p), ("pending", ctypes.c_void_p),
                        ("pendsv_count", ctypes.c_uint64)]

        self.run_api = api = RunApi(ctypes.cast(lib.pix_emu_start, ctypes.c_void_p),
                                    ctypes.pointer(self.exception_api))
        if native_pending:
            api.active = ctypes.addressof(self) + InstructionGate.exception_active.offset
            api.pending = ctypes.addressof(self) + InstructionGate.pending_status.offset
        # A library can serve multiple independent boards.
        invoke = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p,
                                  ctypes.c_uint32)(ctypes.cast(run, ctypes.c_void_p).value)
        pointer = ctypes.byref(api)
        self.run = ctypes.addressof(api)
        self.stop = ctypes.cast(lib.pix_emu_stop, ctypes.c_void_p)
        handle = cpu._handle

        def resume(entry):
            cpu._hook_exception = None
            result = invoke(handle, pointer, entry)
            if result < 0:
                cpu.check(-result)
            if cpu._hook_exception is not None:
                raise cpu._hook_exception
            return (api.handler | 1) if result else 0

        return resume

    def install_interrupt(self, cpu, hook_type, handler):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib

        callback = getattr(self.library, "pix_interrupt", None)
        if callback is None or not hasattr(self, "exception_api"):
            return False

        def fallback(number):
            try:
                if number < 0:
                    raise CpuError(-number)
                handler(cpu, number, None)
            except Exception as error:
                cpu._hook_exception = error
                cpu.emu_stop()

        self.interrupt_api = InterruptApi(ctypes.addressof(self), ctypes.pointer(self.exception_api),
                                          _Interrupt(fallback))
        handle = hook_id()
        status = lib.pix_hook_add(cpu._handle, ctypes.byref(handle), hook_type, callback,
                                   ctypes.byref(self.interrupt_api), 1, 0)
        if status:
            raise CpuError(status)
        return True

    def install_lcd_control_read(self, cpu, read_hook, address):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib

        callback = getattr(self.library, "pix_lcd_control_read", None)
        if callback is None:
            return False
        self.lcd_memory = MemoryApi(ctypes.cast(lib.pix_mem_read, ctypes.c_void_p),
                                    ctypes.cast(lib.pix_mem_write, ctypes.c_void_p))
        handle = hook_id()
        status = lib.pix_hook_add(
            cpu._handle, ctypes.byref(handle), read_hook, callback,
            ctypes.byref(self.lcd_memory), address, address + 3,
        )
        if status:
            raise CpuError(status)
        return True

    def install_lcd_control_write(self, cpu, write_hook, address, data_address, transfer):
        from pix_cpu import CpuError
        from pix_cpu import hook_id, lib

        callback = getattr(self.library, "pix_lcd_control_write", None)
        if callback is None:
            return False

        def receive(mode, data):
            try:
                transfer(mode, data)
            except Exception as error:
                cpu._hook_exception = error
                cpu.emu_stop()

        self.lcd_write = LcdWriteApi(ctypes.cast(lib.pix_mem_read, ctypes.c_void_p),
                                    _LcdTransfer(receive), data_address)
        handle = hook_id()
        status = lib.pix_hook_add(
            cpu._handle, ctypes.byref(handle), write_hook, callback,
            ctypes.byref(self.lcd_write), address, address + 3,
        )
        if status:
            raise CpuError(status)
        return True

# SPDX-License-Identifier: GPL-3.0-or-later
"""Bindings for the in-process Pix Cortex-M interpreter."""
import ctypes as c
from pathlib import Path
import sys

HOOK_CODE, HOOK_MEM_READ, HOOK_MEM_WRITE, HOOK_INTR, HOOK_MEM_INVALID = 1, 2, 4, 8, 16
MEM_READ = 16
PROT_READ, PROT_WRITE, PROT_EXEC, PROT_ALL = 1, 2, 4, 7
for i, name in enumerate(['R%d' % j for j in range(13)] +
                         'SP LR PC MSP PSP XPSR CONTROL PRIMASK FAULTMASK BASEPRI'.split()):
    globals()['REG_' + name] = i
hook_id = c.c_size_t
lib = c.CDLL(str(Path(__file__).with_name('pix_instruction_gate' + ('.dll' if sys.platform == 'win32' else '.so'))))
P, U, L, N = c.c_void_p, c.c_uint32, c.c_uint64, c.c_size_t
lib.pix_cpu_new.restype = P
lib.pix_cpu_error.restype = c.c_char_p
for key, signature in {
        'cpu_free': [P], 'cpu_error': [P], 'reg_read': [P,U,P], 'reg_write': [P,U,P],
        'mem_read': [P,L,P,N], 'mem_write': [P,L,P,N], 'map': [P,U,N,U,P],
        'protect': [P,U,N,U], 'mmio_map': [P,U,N,P,P,P,P], 'hook_add': [P,P,U,P,P,L,L],
        'emu_start': [P,L,L,L,N], 'emu_stop': [P]}.items():
    getattr(lib, 'pix_' + key).argtypes = signature
lib.pix_cpu_free.restype = None


class CpuError(Exception):
    pass


class Cpu:
    def __init__(self):
        self._handle = P(lib.pix_cpu_new())
        if not self._handle:
            raise MemoryError()
        self._refs = []
        self._hook_exception = None

    def __del__(self):
        if getattr(self, '_handle', None):
            lib.pix_cpu_free(self._handle)

    def check(self, status):
        if status:
            raise CpuError(status, lib.pix_cpu_error(self._handle).decode())

    def reg_read(self, reg):
        value = U()
        self.check(lib.pix_reg_read(self._handle, reg, c.byref(value)))
        return value.value

    def reg_write(self, reg, value):
        self.check(lib.pix_reg_write(self._handle, reg, c.byref(U(value))))

    def mem_map(self, addr, size, perms=7):
        buf = c.create_string_buffer(size)
        self._refs.append(buf)
        self.mem_map_ptr(addr, size, perms, buf)

    def mem_map_ptr(self, addr, size, perms, ptr):
        self.check(lib.pix_map(self._handle, addr, size, perms, ptr))

    def mem_protect(self, addr, size, perms):
        self.check(lib.pix_protect(self._handle, addr, size, perms))

    def mem_read(self, addr, size):
        buf = c.create_string_buffer(size)
        self.check(lib.pix_mem_read(self._handle, addr, buf, size))
        return bytearray(buf.raw)

    def mem_write(self, addr, data):
        data = bytes(data)
        self.check(lib.pix_mem_write(self._handle, addr, data, len(data)))

    def callback(self, signature, fn, user):
        def invoke(_, *args):
            try:
                return fn(self, *args[:-1], user)
            except Exception as exc:
                self._hook_exception = exc
                self.emu_stop()
                return 0
        cb = c.CFUNCTYPE(*signature)(invoke)
        self._refs.append(cb)
        return cb

    def hook_add(self, kind, fn, user_data=None, begin=1, end=0):
        sig = ((None,P,L,U,P) if kind == HOOK_CODE else
               (None,P,U,P) if kind == HOOK_INTR else
               (c.c_int if kind == HOOK_MEM_INVALID else None,P,U,L,U,c.c_int64,P))
        handle = hook_id()
        self.check(lib.pix_hook_add(self._handle, c.byref(handle), kind,
                                    self.callback(sig, fn, user_data), None, begin, end))
        return handle.value

    def mmio_map(self, addr, size, read, rdata, write, wdata):
        self.check(lib.pix_mmio_map(self._handle, addr, size,
                   self.callback((L,P,L,U,P), read, rdata), None,
                   self.callback((None,P,L,U,L,P), write, wdata), None))

    def emu_start(self, entry, end, timeout=0, count=0):
        self._hook_exception = None
        status = lib.pix_emu_start(self._handle, entry, end, timeout, count)
        if self._hook_exception:
            raise self._hook_exception
        self.check(status)

    def emu_stop(self):
        self.check(lib.pix_emu_stop(self._handle))

# SPDX-License-Identifier: GPL-3.0-or-later
"""Nonblocking Windows playback for the Pix PWM stream."""

import ctypes as c

from pwm_audio import BLOCK_TICKS, SAMPLE_RATE, SAMPLES_PER_TICK


PREROLL = bytes(2 * SAMPLES_PER_TICK * BLOCK_TICKS * 2)
MAX_QUEUED_BYTES = SAMPLE_RATE * 2 // 5


class WaveFormat(c.Structure):
    _pack_ = 1
    _fields_ = [
        ("tag", c.c_uint16), ("channels", c.c_uint16), ("rate", c.c_uint32),
        ("bytes_per_second", c.c_uint32), ("alignment", c.c_uint16),
        ("bits_per_sample", c.c_uint16), ("extra_size", c.c_uint16),
    ]


class WaveHeader(c.Structure):
    _fields_ = [
        ("data", c.c_void_p), ("length", c.c_uint32), ("recorded", c.c_uint32),
        ("user", c.c_size_t), ("flags", c.c_uint32), ("loops", c.c_uint32),
        ("next", c.c_void_p), ("reserved", c.c_size_t),
    ]


class WaveOut:
    def __init__(self):
        self.api = c.WinDLL("winmm")
        self.handle = c.c_void_p()
        self.queued = []
        self.api.waveOutOpen.argtypes = (
            c.POINTER(c.c_void_p), c.c_uint32, c.POINTER(WaveFormat),
            c.c_size_t, c.c_size_t, c.c_uint32,
        )
        for name in ("waveOutPrepareHeader", "waveOutWrite", "waveOutUnprepareHeader"):
            getattr(self.api, name).argtypes = (c.c_void_p, c.POINTER(WaveHeader), c.c_uint)
        self.api.waveOutReset.argtypes = self.api.waveOutClose.argtypes = (c.c_void_p,)
        format_ = WaveFormat(1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16, 0)
        status = self.api.waveOutOpen(c.byref(self.handle), 0xffffffff, c.byref(format_), 0, 0, 0)
        if status:
            raise OSError(f"waveOutOpen returned {status}")

    def collect(self):
        remaining = []
        for buffer, header in self.queued:
            if header.flags & 1 and not self.api.waveOutUnprepareHeader(
                self.handle, c.byref(header), c.sizeof(header)
            ):
                continue
            remaining.append((buffer, header))
        self.queued = remaining

    def write(self, data):
        self.collect()
        if not self.queued:
            # Keep two blocks of headroom for scheduling jitter at start and after underruns.
            data = PREROLL + data
        if sum(header.length for _, header in self.queued) + len(data) > MAX_QUEUED_BYTES:
            return
        buffer = c.create_string_buffer(data)
        header = WaveHeader(c.addressof(buffer), len(data))
        args = (self.handle, c.byref(header), c.sizeof(header))
        if self.api.waveOutPrepareHeader(*args):
            return
        if self.api.waveOutWrite(*args):
            self.api.waveOutUnprepareHeader(*args)
            return
        self.queued.append((buffer, header))

    def close(self):
        self.api.waveOutReset(self.handle)
        self.collect()
        self.api.waveOutClose(self.handle)

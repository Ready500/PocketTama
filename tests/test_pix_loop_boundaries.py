# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare bounded firmware loops with scalar Thumb at every instruction edge."""
import struct
import unittest

import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate


class LoopBoundaryTests(unittest.TestCase):
    def compare(self, entries, words, regs, data, count):
        cpus = []
        for scalar in (False, True):
            cpu = create_cpu()
            cpu.mem_map(entries[0] & ~0xffff, 0x10000)
            cpu.mem_map(0x30000000, 4096)
            cpu.mem_write(0x30000000, data)
            gate = InstructionGate.install(cpu, arm.HOOK_CODE, lambda core, *_: core.emu_stop(), False)
            if scalar:
                cpu.hook_add(arm.HOOK_CODE, lambda *_: None)
            cpus.append((cpu, gate))
        for pc in entries:
            for cpu, gate in cpus:
                cpu.mem_write(pc, struct.pack('<%dH' % len(words), *words))
            for limit in range(1, count+1):
                states = []
                for cpu, gate in cpus:
                    for i in range(13):
                        cpu.reg_write(arm.REG_R0+i, regs.get(i, 0))
                    cpu.reg_write(arm.REG_XPSR, 0x61000000)
                    gate.executed, gate.deadline = 0, limit
                    cpu.emu_start(pc | 1, 0xffffffff)
                    self.assertEqual(gate.executed, limit)
                    states.append([cpu.reg_read(i) for i in range(19)])
                self.assertEqual(*states, msg=(hex(pc),limit))

    def test_divisor_normalization(self):
        words = (0xf04f,0x600,0x2b00,0xbf1f,0xfab3,0xf583,0xfa03,
                 0xf405,0xfa24,0xf605,0x405e,0xbf12,0x4316,0xfab2,
                 0xf582,0xfa02,0xf405,0xf1c5,0x520,0xbf1e,0xfa22,
                 0xfc05,0xea44,0x40c,0x3520,0xea56,0x4c04,0xea4f,
                 0x4414,0xbf18,0x1c64,0xf04f,0x800,0xf04f,0x900)
        for value in (1, 3, 0xffff, 0x10001, 0x80000000, 0xffffffff):
            with self.subTest(value=value):
                normalized = value << (32-value.bit_length())
                self.compare((0x738a, 0x72aa), words, {2:value}, bytes(4),
                             14 if normalized & 0xffff else 13)

    def test_lookup(self):
        data = bytearray(512)
        for i in (1, 3, 5):
            struct.pack_into('<HH', data, 32*i+18, i, 7)
        self.compare((0x1004545e, 0x1004e0e2),
                     (0xeb03,0x1042,0x3010,0x8886,0x428e,0xd102,0x8846,0x42a6,0xd005,0x1c52,0x4295,0xdcf3),
                     {1:7,3:0x30000000,4:5,5:9}, bytes(data), 54)

    def test_ordered(self):
        data = bytearray(512)
        for i in range(10):
            struct.pack_into('<I', data, i*4, 0x30000100+4*i)
            struct.pack_into('<I', data, 256+i*4, i//2)
        self.compare((0x10044e58, 0x1004dadc),
                     (0x1c53,0x461d,0xf850,0x4022,0xf850,0x3023,0x6826,0x681f,0x42be,0xd907,
                      0xf840,0x4025,0xf840,0x3022,0x2a00,0xdd02,0x1e52,0xe000,0x1c52,0x428a,0xdbea),
                     {0:0x30000000,1:9}, bytes(data), 99)

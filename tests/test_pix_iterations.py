# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import unittest

import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate


class IterationTests(unittest.TestCase):
    def compare(self, pc, code, regs, data, cost, watch=False):
        for limit in range(1, cost + 1):
            states = []
            for scalar in (False, True):
                cpu = create_cpu()
                cpu.mem_map(0, 0x10000)
                cpu.mem_map(0x10044000, 0xb000)
                cpu.mem_write(pc, bytes.fromhex(code) + bytes(8))
                for address, value in data.items():
                    cpu.mem_write(address, struct.pack('<I', value))
                for reg, value in enumerate(regs):
                    cpu.reg_write(reg, value)
                gate = InstructionGate.install(cpu, arm.HOOK_CODE, None, False)
                gate.service = type(gate.service)(cpu.emu_stop)
                gate.deadline = limit
                if scalar:
                    cpu.hook_add(arm.HOOK_CODE, lambda *args: None)
                reads = []
                if watch:
                    cpu.hook_add(arm.HOOK_MEM_READ,
                                 lambda c, k, a, n, v, u: reads.append((a, n, gate.executed)),
                                 begin=0x2000, end=0x3000)
                cpu.emu_start(pc | 1, 0xffffffff)
                states.append(([cpu.reg_read(i) for i in range(19)],
                               gate.executed, reads, cpu.mem_read(0x2000, 128)))
            self.assertEqual(*states, msg=(hex(pc), limit))

    def test_search(self):
        code = '03eb4210103086888e4202d14688a64205d0521c9542f3dc'
        for key, cost in ((1, 8), (2, 11)):
            for pc in (0x1004545e, 0x1004e0e2):
                self.compare(pc, code, [0, key, 0, 0x2000, 3, 5],
                             {0x2014: 2}, cost)

    def test_ordered_pair(self):
        code = ('531c1d4650f8224050f8233026681f68be4207d940f8254040f82230'
                '002a02dd521e00e0521c8a42eadb')
        for value in (1, 9):
            for pc in (0x10044e58, 0x1004dadc):
                self.compare(pc, code, [0x2000, 2, 0],
                             {0x2000: 0x2010, 0x2004: 0x2020, 0x2010: value, 0x2020: 5}, 11)

    def test_word_mismatch(self):
        for watch in (False, True):
            self.compare(0x7842, '042a0dd310c808c9121f9c42f8d0',
                         [0x2000, 0x2004, 12], {0x2000: 7, 0x2004: 8}, 7, watch)

    def test_matching_prefix(self):
        for last in (4, 5):
            self.compare(0x7842, '042a0dd310c808c9121f9c42f8d0',
                         [0x2000, 0x2010, 12],
                         {0x2000: 1, 0x2010: 1, 0x2008: 4, 0x2018: last}, 21)

    def test_ready_entry(self):
        for pc in (0x600e, 0x60ee):
            for watch in (False, True):
                self.compare(pc, '00eb800251f82220002af7d0', [2, 0x2000],
                             {0x2028: 3}, 4, watch)

    def test_stack_watch(self):
        cpu = create_cpu()
        cpu.mem_map(0, 0x4000)
        cpu.mem_write(0x1000, bytes.fromhex('70b470bc'))
        cpu.reg_write(arm.REG_SP, 0x3000)
        addresses = []
        cpu.hook_add(arm.HOOK_MEM_WRITE,
                     lambda c, k, a, n, v, u: addresses.append(a),
                     begin=0x2ff8, end=0x2ffb)
        cpu.emu_start(0x1001, 0x1004)
        self.assertEqual(addresses, [0x2ff8])
        self.assertEqual(cpu.reg_read(arm.REG_SP), 0x3000)

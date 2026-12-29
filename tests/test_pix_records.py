# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import unittest

import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate


class RecordTests(unittest.TestCase):
    def compare(self, pc, code, regs, words, cost, watch=None, point=False):
        boards = []
        for scalar in (False, True):
            cpu = create_cpu()
            cpu.mem_map(0x10044000, 0xb000)
            cpu.mem_map(0x18000000, 0x1000)
            cpu.mem_map(0x30000000, 0x10000)
            for offset, data in code.items():
                cpu.mem_write(pc+offset, bytes.fromhex(data))
            gate = InstructionGate.install(cpu, arm.HOOK_CODE, None, False)
            gate.service = type(gate.service)(cpu.emu_stop)
            if scalar:
                cpu.hook_add(arm.HOOK_CODE, lambda *args: None)
            events = []
            if watch:
                cpu.hook_add(arm.HOOK_MEM_WRITE,
                             lambda c, k, a, n, v, u, e=events: e.append((a, v, c.reg_read(15))),
                             begin=watch, end=watch+3)
            if point:
                cpu.hook_add(arm.HOOK_CODE, lambda c, a, n, u, e=events: e.append(a),
                             begin=pc+0x3c4, end=pc+0x3c4)
            boards.append((cpu, gate, events))
        for limit in range(1, cost+1):
            states = []
            for cpu, gate, events in boards:
                events.clear()
                cpu.mem_write(0x18000000, bytes(0x1000))
                cpu.mem_write(0x30000000, bytes(0x10000))
                for address, value in words.items():
                    cpu.mem_write(address, struct.pack('<I', value))
                cpu.reg_write(arm.REG_XPSR, 0x6100000e)
                for i in range(15):
                    cpu.reg_write(i, regs.get(i, i+100))
                cpu.reg_write(arm.REG_PSP, 0x18000200)
                cpu.reg_write(arm.REG_BASEPRI, 0x30 if pc==0x358 else 0)
                gate.executed, gate.deadline = 0, limit
                gate.exception_active = 14
                cpu.emu_start(pc | 1, 0xffffffff)
                states.append(([cpu.reg_read(i) for i in range(23)], gate.executed,
                               list(events), cpu.mem_read(0x18000000, 0x1000),
                               cpu.mem_read(0x30000000, 0x10000)))
            self.assertEqual(states[0], states[1], (hex(pc), limit))


    def test_record(self):
        code = {0: '2de9f34f81b0054600240027002668780090d5f814a04ff480384ff40049002807d0',
                0x32: '5746f7e0', 0x226: '95f800a0baf1000f0dd0',
                0x24c: '4ff480414ff44042baf10d0f13d2dfe80af0b3',
                0x3c4: 'b819286202996962bde8fe8f'}
        obj = 0x30000200
        regs = {0: obj, 1: 0x76543210, 13: 0x18000800, 14: 0x10044001}
        for pc in (0x10044992, 0x1004d616):
            for value in (0, 123, 0xffffffff):
                self.compare(pc, code, regs, {obj+20: value}, 28)
            self.compare(pc, code, regs, {}, 28, watch=obj+32)
            self.compare(pc, code, regs, {}, 28, point=True)
            self.compare(pc, code, regs, {obj: 1}, 18)
            self.compare(pc, code, regs, {obj: 256}, 13)

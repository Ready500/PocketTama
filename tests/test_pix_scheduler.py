# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import unittest

import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate


class SchedulerTests(unittest.TestCase):
    def compare(self, pc, code, regs, words, cost, watch=None, force=0):
        boards = []
        for scalar in (False, True):
            cpu = create_cpu()
            cpu.mem_map(0, 0x10000)
            cpu.mem_map(0x18000000, 0x1000)
            cpu.mem_map(0x30000000, 0x10000)
            cpu.mem_write(pc, bytes.fromhex(code))
            gate = InstructionGate.install(cpu, arm.HOOK_CODE, None, False)
            gate.service = type(gate.service)(cpu.emu_stop)
            if scalar:
                cpu.hook_add(arm.HOOK_CODE, lambda *args: None)
            events = []
            if watch:
                cpu.hook_add(arm.HOOK_MEM_WRITE,
                             lambda c, k, a, n, v, u, e=events: e.append((a, v, c.reg_read(15))),
                             begin=watch, end=watch+3)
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
                gate.force, gate.exception_active = force, 14
                cpu.emu_start(pc | 1, 0xffffffff)
                states.append(([cpu.reg_read(i) for i in range(23)], gate.executed,
                               list(events), cpu.mem_read(0x18000000, 0x1000),
                               cpu.mem_read(0x30000000, 0x10000)))
            self.assertEqual(states[0], states[1], (hex(pc), limit))

    def test_save_context(self):
        for watch in (None, 0x180001e4):
            self.compare(0x330, 'eff30980bff36f8f0f4b1a6820e9f00f106008b54ff03000'
                         '80f31188bff34f8fbff36f8f', {13: 0x18000800, 14: 0xfffffffd},
                         {0x378: 0x30000100, 0x30000100: 0x30000200}, 11, watch)

    def test_restore_context(self):
        self.compare(0x358, '4ff0000080f31188bde8084019680868b0e8f00f80f30988bff36f8f7047',
                     {13: 0x180007f8}, {0x180007f8: 0x30000100, 0x180007fc: 0x901,
                     0x30000100: 0x30000200, 0x30000200: 0x180001e0, 0x180001ec: 12345}, 9)

    def test_ready_list_rotation(self):
        for pc, base in ((0x60ee, 0x3000e770), (0x600e, 0x3000e978)):
            for wrap in (False, True):
                head = base+20
                for watch in (None, head+4):
                    self.compare(pc, '00eb800251f82220002af7d000eb800201eb82014a685268'
                                 '4a6001f10804a24201d152684a604968c96819601861',
                                 {0: 2, 1: base, 3: 0x30000100},
                                 {pc-4: 0x1e40b1c0, head: 1, head+4: 0x30000200,
                                  0x30000204: head+8 if wrap else 0x30000300,
                                  head+12: 0x30000300, 0x3000030c: 0x30000500},
                                 24 if wrap else 22, watch, int(wrap))

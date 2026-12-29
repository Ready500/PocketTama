# SPDX-License-Identifier: GPL-3.0-or-later
import unittest

import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate


class DivisionSetupTests(unittest.TestCase):
    def compare(self, pc, code, regs, cost):
        boards = []
        for scalar in (False, True):
            cpu = create_cpu()
            cpu.mem_map(0x7000, 0x1000)
            cpu.mem_write(pc, bytes.fromhex(code))
            gate = InstructionGate.install(cpu, arm.HOOK_CODE, None, False)
            gate.service = type(gate.service)(cpu.emu_stop)
            if scalar:
                cpu.hook_add(arm.HOOK_CODE, lambda *args: None)
            boards.append((cpu, gate))
        for limit in range(1, cost + 1):
            states = []
            for cpu, gate in boards:
                cpu.reg_write(arm.REG_XPSR, 0xf1000000)
                for i in range(13):
                    cpu.reg_write(i, regs.get(i, i + 100))
                gate.executed, gate.deadline = 0, limit
                cpu.emu_start(pc | 1, 0xffffffff)
                states.append(([cpu.reg_read(i) for i in range(16)],
                               cpu.reg_read(arm.REG_XPSR), gate.executed))
            self.assertEqual(states[0], states[1], (hex(pc), regs, limit))

    def test_normalization(self):
        code = ('4ff00006002b1fbfb3fa83f503fa05f424fa05f65e4012bf1643b2fa82f502fa05f4c5'
                'f120051ebf22fa05fc44ea0c04203556ea044c4fea144418bf641c4ff000084ff00009')
        for pc in (0x738a, 0x72aa):
            for divisor in (1, 3, 0x10001, 0x80008000, 0xffffffff):
                self.compare(pc, code, {2: divisor, 3: 0}, 13 + (divisor > 65535))
            self.compare(pc, code, {2: 3, 3: 1}, 13)

# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import unittest

import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate


class BlockTests(unittest.TestCase):
    def board(self, *code):
        cpu = create_cpu()
        cpu.mem_map(0, 0x4000)
        cpu.mem_write(0x1000, struct.pack('<%dH' % len(code), *code))
        gate = InstructionGate.install(cpu, arm.HOOK_CODE, self.fail, False)
        return cpu, gate

    def test_patch_and_until(self):
        cpu, g = self.board(0x2001, 0x3002, 0x3003)
        cpu.emu_start(0x1001, 0x1006)
        self.assertEqual(cpu.reg_read(0), 6)
        cpu.mem_write(0x1002, struct.pack('<H', 0x3007))
        cpu.emu_start(0x1001, 0x1006)
        self.assertEqual(cpu.reg_read(0), 11)
        cpu.emu_start(0x1001, 0x1004)
        self.assertEqual((cpu.reg_read(0), g.executed), (8, 8))

    def test_deadline_and_input_poll(self):
        for poll in (False, True):
            cpu, g = self.board(0x2001, 0x3002, 0x3003)
            g.executed = 16382
            if poll:
                g.poll_window = 1
            else:
                g.deadline = 16384
            g.service = type(g.service)(cpu.emu_stop)
            cpu.emu_start(0x1001, 0x1006)
            self.assertEqual((cpu.reg_read(0), cpu.reg_read(15), g.executed),
                             (3, 0x1004, 16384))

    def test_mid_block_hooks(self):
        cpu, g = self.board(0x2001, 0x3002, 0x3003)
        seen = []
        cpu.hook_add(arm.HOOK_CODE, lambda c, pc, n, u: seen.append((pc, c.reg_read(0))),
                     begin=0x1002, end=0x1002)
        cpu.emu_start(0x1001, 0x1006)
        self.assertEqual(seen, [(0x1002, 1)])

    def test_thumb2_ram_and_watchpoint(self):
        cpu, g = self.board(0x2007, 0xf8c1, 0x0004, 0x2201, 0xf8d1, 0x2004)
        cpu.reg_write(1, 0x2000)
        cpu.emu_start(0x1001, 0x100c)
        self.assertEqual(cpu.reg_read(2), 7)
        seen = []
        cpu.hook_add(arm.HOOK_MEM_READ,
                     lambda c, k, a, n, v, u: seen.append((a, n, c.reg_read(15))),
                     begin=0x2004, end=0x2007)
        cpu.emu_start(0x1001, 0x100c)
        self.assertEqual(seen, [(0x2004, 4, 0x1008)])
        self.assertEqual((cpu.reg_read(2), g.executed), (7, 8))

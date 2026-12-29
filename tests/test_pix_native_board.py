# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the production C board with synthetic guest instructions."""
import ctypes as c
from datetime import datetime
import struct
import unittest

from pix_cpu import HOOK_CODE
import pix_cpu as arm
from boot_probe import create_cpu
from instruction_gate import InstructionGate
from native_board import Clock, NativeBoard, Nor
from i2c import ClockRegisters
import hashlib


class NativeBoardTests(unittest.TestCase):
    def setUp(self):
        self.make_board(60000 if self._testMethodName == "test_host_cannot_jump_rtc" else 100)

    def make_board(self, budget):
        cpu = self.cpu = create_cpu()
        cpu.mem_map(0, 65536)
        cpu.mem_map(0x60000000, 0x800000)
        cpu.mem_map(0xe000e000, 4096)
        for a in (0x40003000, 0x40006000, 0x40050000):
            cpu.mem_map(a, 4096)
        self.sram = c.create_string_buffer(0x40000)
        self.external = c.create_string_buffer(0x800000)
        self.xip = c.create_string_buffer(0x800000)
        self.nor = Nor(cpu, self.xip, 0)
        self.clock = Clock()
        gate = self.gate = InstructionGate.install(cpu, HOOK_CODE, self.fail, False)
        self.clock.lib = gate.library
        gate.exception_handlers(tuple(getattr(arm, 'REG_' + name)
                                for name in ('R0','R1','R2','R3','R12','LR','PC','XPSR')))
        gate.runner(cpu, True)
        self.board = NativeBoard(cpu, gate, self.sram, self.external, self.clock, self.nor,
                                 budget, 96000000, 18, 96000000, len(self.xip), self._testMethodName == "test_party_assets")

    def run_thumb_program(self, ops, limit):
        import gc
        gc.collect()
        self.make_board(limit)
        cpu = self.cpu
        cpu.mem_map(0x18000000, 4096)
        cpu.mem_write(0x18000000, bytes.fromhex("0192c4fa"))
        cpu.reg_write(arm.REG_R6, 0x18000000)
        cpu.reg_write(arm.REG_R7, 0x40003000)
        words = [0xbf00]*5 + ops + [0xe7fe]
        cpu.mem_write(0x1000, struct.pack('<%dH' % len(words), *words))
        self.board.run(0x1001, lambda *args: 0)
        regs = [arm.REG_R0+i for i in range(13)]
        regs.extend([arm.REG_SP, arm.REG_LR, arm.REG_PC, arm.REG_XPSR])
        return (self.gate.executed, tuple(cpu.reg_read(r) for r in regs),
                bytes(cpu.mem_read(0x18000000, 16)))

    def test_resume_restores_pendsv_and_systick_priorities(self):
        # Set distinct SHPR3 priorities via guest STR, then resume on a
        # fresh board just as a new replay segment would.
        self.cpu.reg_write(arm.REG_R0, 0xe000ed20)
        self.cpu.reg_write(arm.REG_R1, 0x80e00000)
        self.cpu.mem_write(0x1000, bytes.fromhex('0160fee7'))
        self.board.run(0x1001, lambda *args: 0)
        self.assertEqual((self.gate.pend_priority, self.gate.tick_priority), (224, 128))
        lib = self.board.lib
        snapshot = c.create_string_buffer(lib.pix_suspend_size())
        self.assertEqual(lib.pix_suspend(self.board.state, snapshot), 1)
        issued = self.gate.executed
        self.make_board(100)
        lib.pix_resume(self.board.state, snapshot)
        self.assertEqual(self.gate.executed, issued)
        self.assertEqual((self.gate.pend_priority, self.gate.tick_priority), (224, 128))

    def test_saturation_and_link_address(self):
        # USAT R1,#1,R0, followed by SUBW LR,PC,#9.
        self.cpu.mem_write(0x1000, bytes.fromhex('80f30101aff2090e'))
        for value, expected, saturated in ((1, 1, False), (2, 1, True), (0xffffffff, 0, True)):
            self.cpu.reg_write(arm.REG_R0, value)
            self.cpu.reg_write(arm.REG_XPSR, 1 << 24)
            self.cpu.emu_start(0x1001, 0x1008)
            self.assertEqual(self.cpu.reg_read(arm.REG_R1), expected)
            self.assertEqual(bool(self.cpu.reg_read(arm.REG_XPSR) & (1 << 27)), saturated)
            self.assertEqual(self.cpu.reg_read(arm.REG_LR), 0xfff)

    def test_cpu_rejects_bad_fetch_and_undefined_instruction(self):
        with self.assertRaisesRegex(arm.CpuError, 'fetch'):
            self.cpu.emu_start(0x20001, 0x20002)
        self.cpu.mem_write(0x1000, bytes.fromhex('00de'))
        with self.assertRaisesRegex(arm.CpuError, 'unknown'):
            self.cpu.emu_start(0x1001, 0x1002)

    def test_thumb_reference_snapshots(self):
        programs = [
            # Carry, borrow, rotate, conditional branch and IT.
            [0x2001, 0x07c0, 0x2101, 0x1842, 0x4188, 0x41c8, 0x2800,
             0xbf0c, 0x2201, 0x2202, 0x3203, 0x2a05, 0xd000, 0x2301, 0x2402],
            # Exercise the Thumb-2 integer path.
            [0xf241, 0x2034, 0xf2c8, 0x1001, 0x2107, 0xfbb0, 0xf2f1,
             0xfb90, 0xf3f1, 0xfb01, 0xf402, 0xfab0, 0xf580, 0xf201, 0x0109],
            # Loads, delegated stores and device reads, decrement loop.
            [0x6830, 0x7871, 0x8872, 0xf8d6, 0x3000, 0x6073, 0x683c,
             0x2504, 0x3501, 0x3d02, 0xd1fc],
        ]
        # Final register and memory snapshots recorded with RC128.
        expected = iter([
            (8, (2147483648, 1, 0, 0, 0, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4112, 16777216), '0192c4fa000000000000000000000000'),
            (17, (1073741823, 1, 5, 0, 0, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4134, 1627389952), '0192c4fa000000000000000000000000'),
            (47, (1073741823, 1, 5, 0, 2, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4136, 553648128), '0192c4fa000000000000000000000000'),
            (8, (2164331060, 7, 0, 0, 0, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4116, 16777216), '0192c4fa000000000000000000000000'),
            (17, (2164331060, 16, 309190151, 3990590691, 2164331057, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4136, 16777216), '0192c4fa000000000000000000000000'),
            (47, (2164331060, 16, 309190151, 3990590691, 2164331057, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4136, 16777216), '0192c4fa000000000000000000000000'),
            (8, (4207186433, 146, 64196, 0, 0, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4112, 1090519040), '0192c4fa000000000000000000000000'),
            (17, (4207186433, 146, 64196, 4207186433, 0, 2, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4126, 553648128), '0192c4fa0192c4fa0000000000000000'),
            (47, (4207186433, 146, 64196, 4207186433, 0, 0, 402653184, 1073754112, 0, 0, 0, 0, 0, 0, 0, 4128, 1627389952), '0192c4fa0192c4fa0000000000000000'),
        ])
        for ops in programs:
            for budget in (8, 17, 47):
                i, values, mem = next(expected)
                with self.subTest(budget=budget, op=hex(ops[0])):
                    self.assertEqual(self.run_thumb_program(ops, budget), (i, values, bytes.fromhex(mem)))

    def test_optional_cpu_profiler(self):
        from unittest.mock import patch
        with patch.dict('os.environ', PIX_CPU_PROFILE='1'):
            self.make_board(100)
        self.cpu.mem_write(0x1000, b'\xfe\xe7')
        self.board.run(0x1001, lambda *args: 0)
        report = self.gate.profile_report()
        self.assertEqual(report['hot'], {'0x1000': 100})
        self.assertEqual(report['vectors'], {0: 100})
        self.assertEqual(report['idle'] + report['helpers'], 0)

    def test_compare_deadlines(self):
        def run(pc, limit, mismatch):
            import gc
            gc.collect()
            self.make_board(limit)
            cpu = self.cpu
            cpu.mem_map(0x18000000, 4096)
            cpu.mem_write(0x18000100 + mismatch, b'\x11')
            # Compare words until mismatch or exhausted, then spin.
            cpu.mem_write(pc, bytes.fromhex('042a0dd310c808c9121f9c42f8d0fee7'))
            cpu.mem_write(pc+32, b'\xfe\xe7')
            for i, value in enumerate((0x18000000, 0x18000100, 128)):
                cpu.reg_write(arm.REG_R0+i, value)
            self.board.run(pc | 1, lambda *args: 0)
            return (self.gate.executed, cpu.reg_read(arm.REG_PC)-pc,
                    cpu.reg_read(arm.REG_XPSR),
                    tuple(cpu.reg_read(arm.REG_R0+i) for i in range(5)))
        for limit, mismatch in ((13, 30), (14, 30), (33, 2), (54, 29),
                                (56, 29), (120, 63), (230, 129)):
            self.assertEqual(run(0x7842, limit, mismatch), run(0x4842, limit, mismatch))

    def test_combined_sleep_and_panel_hooks(self):
        self.cpu.mem_map(0x10000000, 0x50000)
        for party, latch, panel in ((False, 0x1003bf78, 0x1003f09a),
                                    (True, 0x10044a42, 0x10047bd2)):
            self.gate.party_idle = party
            seen = []
            def record(cpu, address, size, data):
                seen.append(address)
            addresses = [0x610, latch, panel]
            self.gate.install_fast_paths(self.cpu, dict.fromkeys(addresses, record))
            for pc in addresses:
                self.cpu.mem_write(pc, b'\x00\xbf')
                self.cpu.emu_start(pc | 1, pc+2)
            self.assertEqual(seen, addresses)

    def test_ready_priority_scan(self):
        # Compare with the same block relocated outside the optimized PCs.
        def run(party, scalar, priority, limit):
            import gc
            gc.collect()
            self.make_board(limit)
            pc = (0x600e if party else 0x60ee) + (256 if scalar else 0)
            self.gate.party_idle = party
            base = 0x3000e978 if party else 0x3000e770
            self.cpu.mem_map(0x3000e000, 4096)
            self.cpu.mem_write(base+priority*20, struct.pack('<I', 1))
            self.cpu.mem_write(pc-4, bytes.fromhex('c0b1401e00eb800251f82220002af7d0fee7'))
            self.cpu.reg_write(arm.REG_R0, 6)
            self.cpu.reg_write(arm.REG_R1, base)
            self.board.run(pc | 1, lambda *args: 0)
            return (self.gate.executed, self.cpu.reg_read(arm.REG_PC)-pc,
                    self.cpu.reg_read(arm.REG_XPSR),
                    self.cpu.reg_read(arm.REG_R0), self.cpu.reg_read(arm.REG_R2))
        for party in (False, True):
            for priority, limit in ((6, 32), (3, 35), (0, 12), (0, 17), (0, 38), (0, 47)):
                self.assertEqual(run(party, False, priority, limit),
                                 run(party, True, priority, limit))

    def test_host_cannot_jump_rtc(self):
        ticks = []
        def event(kind, arg, data, length):
            if kind == 4:
                ticks.append(arg)
                return 86400000
            return 0
        self.clock.registers[:] = ClockRegisters().registers
        self.cpu.mem_write(0x1000, b'\x01\x60\xfe\xe7')
        self.cpu.reg_write(arm.REG_R0, 0xe000e010)
        self.cpu.reg_write(arm.REG_R1, 1)
        self.board.run(0x1001, event)
        self.assertEqual(ticks, list(range(1, 12)))
        self.assertEqual(self.clock.subseconds, 11)

    def test_resume_retries_uncommitted_pacing_edge(self):
        self.make_board(20000)
        self.clock.registers[:] = ClockRegisters().registers
        self.cpu.mem_write(0x1000, b'\x01\x60\xfe\xe7')
        self.cpu.reg_write(arm.REG_R0, 0xe000e010)
        self.cpu.reg_write(arm.REG_R1, 1)
        calls = []

        def event(kind, arg, data, length):
            if kind == 4:
                calls.append((arg, self.gate.executed))
                if len(calls) == 2:
                    return -1
            return 0

        self.board.run(0x1001, event)
        self.assertEqual(self.clock.subseconds, 1)
        lib = self.board.lib
        snapshot = c.create_string_buffer(lib.pix_suspend_size())
        self.assertEqual(lib.pix_suspend(self.board.state, snapshot), 1)
        lib.pix_resume.restype = c.c_uint64
        self.assertEqual(lib.pix_resume(self.board.state, snapshot), 1)
        self.board.run(self.cpu.reg_read(arm.REG_PC) | 1, event)
        self.assertEqual([tick for tick, _ in calls], [1, 2, 2, 3])
        self.assertEqual(calls[1], calls[2])
        self.assertEqual(self.clock.subseconds, 3)

    def test_suspend_resume(self):
        from native_board import Suspension
        from pathlib import Path
        from tempfile import TemporaryDirectory
        from types import SimpleNamespace
        from save_store import SaveStore
        for addr, length in Suspension.regions:
            if addr in (0x18000000, 0x30000000, 0x40018000, 0x40008000, 0x45000000):
                self.cpu.mem_map(addr, length)
        with TemporaryDirectory() as folder:
            store = SaveStore(Path(folder)/'game', bytes(8192))
            state = Suspension(self.board, store)
            self.cpu.mem_write(0x18000000, b'awake')
            self.cpu.reg_write(arm.REG_PC, 0x1234)
            self.gate.executed = 42
            state.save()
            self.gate.executed = 0
            self.cpu.mem_write(0x18000000, bytes(5))
            session = SimpleNamespace(deferred_ticks=123)
            store.rtc_path.write_bytes(b'changed')
            self.assertIsNone(state.restore(session, session))
            self.assertEqual(self.gate.executed, 0)
            store.rtc_path.unlink()
            self.assertEqual(state.restore(session, session), 0x1235)
            self.assertEqual(self.gate.executed, 42)
            self.assertEqual(self.cpu.mem_read(0x18000000, 5), b'awake')
            self.assertFalse(state.path.exists())

    def test_calendar(self):
        source = ClockRegisters(datetime(2024, 2, 28, 23, 59, 59))
        self.clock.registers[:] = source.registers
        self.clock.transfer_active = 1
        self.clock.tick(1350)
        self.assertEqual(bytes(self.clock.registers), source.registers)
        self.clock.end_transfer()
        source.tick(1350)
        self.assertEqual(bytes(self.clock.registers), source.registers)
        self.assertEqual(self.clock.subseconds, 350)

    def store(self, address, value):
        self.cpu.mem_write(0x1000, b'\x01\x60\xfe\xe7')  # str r1,[r0] then branch to self
        self.cpu.reg_write(arm.REG_R0, address)
        self.cpu.reg_write(arm.REG_R1, value)
        self.gate.executed = 0
        self.board.run(0x1001, lambda *args: 0)

    def test_flash_protection_and_nor_program(self):
        self.store(0x60000000, 0xffffffff)
        self.assertEqual(self.cpu.mem_read(0x60000000, 4), bytes(4))
        self.nor.write_bytes(self.nor.save_start, b'\xf0'*4)
        self.store(self.nor.save_start, 0x55555555)
        self.assertEqual(self.cpu.mem_read(self.nor.save_start, 4), b'P'*4)
        self.assertEqual(self.xip[-8192:-8188], b'P'*4)

    def test_dma_rejects_out_of_range(self):
        self.cpu.mem_write(0x1200, b'1234')
        for src, expected in ((65534, bytes(4)), (0x1200, b'1234')):
            self.cpu.mem_write(0x40020000, struct.pack('<4I', 0x2000, 4, 0, src))
            self.store(0x40020008, 1)
            self.assertEqual(self.cpu.mem_read(0x2000, 4), expected)

    def test_camera_jpeg(self):
        def segment(tag, data):
            return bytes((255, tag)) + struct.pack('>H', len(data)+2) + data

        def table(index, codes):
            return bytes([index]+[0]*7+[len(codes)]+[0]*8+codes)

        header = (b'\xff\xd8' + segment(219, bytes([0]+[8]*64))
                  + segment(196, table(0, list(range(12))) + table(16, [0,240]+[
                      r*16+i for r in range(16) for i in range(1,11)]))
                  + segment(192, bytes([8,0,9,0,18,3,1,33,0,2,17,0,3,17,0]))
                  + segment(218, bytes([3,1,0,2,0,3,0,0,63,0])))
        pixels = bytes(i%256 for i in range(18*9*2))
        # Fixed reference from the RC120 Python 3.13 encoder.
        digest = "b081ab8e505815e8188ecb7bf09288e0a5164f3384740877fcf1609629e99904"
        buf = c.create_string_buffer(4096)
        encode = self.gate.library.pix_encode
        n = encode(pixels, len(pixels), header, len(header), buf, len(buf))
        self.assertEqual(hashlib.sha256(buf[:n]).hexdigest(), digest)
        self.assertEqual(encode(pixels, len(pixels), header, len(header), buf, 4), 0)

    def test_party_assets(self):
        self.cpu.mem_map(0x30000000, 0x10000)
        self.board.bind_assets(b'', True)
        self.board.bank = bytes(range(16))
        self.cpu.mem_write(0x24ea, b'\xfe\xe7')
        self.cpu.reg_write(arm.REG_R1, 0x7001)
        self.board.run(0x24eb, lambda *args: 0)
        self.assertEqual(self.cpu.mem_read(0x3000e68c, 16), bytes(range(16)))
        self.assertEqual(self.cpu.mem_read(0x3000e480, 16), bytes(16))
        self.board.bank = b'x'*16
        self.gate.executed = 0
        self.board.run(0x24eb, lambda *args: 0)
        self.assertEqual(self.cpu.mem_read(0x3000e68c, 16), bytes(range(16)))

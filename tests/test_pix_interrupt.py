# SPDX-License-Identifier: GPL-3.0-or-later
"""Native Cortex-M interrupt regression tests for the packaged Pix runtime."""
import struct
import unittest

from pix_cpu import HOOK_CODE, HOOK_INTR
from boot_probe import create_cpu
import pix_cpu as arm
from instruction_gate import InstructionGate


class NativeInterruptTests(unittest.TestCase):
    def make_board(self):
        cpu = create_cpu()
        cpu.mem_map(0, 0x4000)
        cpu.mem_map(0xe000e000, 0x1000)
        cpu.mem_write(0x1000, b'\x00\xbf')  # nop
        cpu.mem_write(0x1100, b'\x70\x47')  # bx lr
        cpu.reg_write(arm.REG_PC, 0x1001)
        cpu.reg_write(arm.REG_R0, 1234)
        gate = InstructionGate.install(cpu, HOOK_CODE, self.fail, False)
        self.assertIsNotNone(gate)
        regs = tuple(getattr(arm, 'REG_' + name)
                     for name in ('R0','R1','R2','R3','R12','LR','PC','XPSR'))
        enter, restore = gate.exception_handlers(regs)
        events = []

        def fallback(core, number, data):
            events.append(number)
            core.emu_stop()

        self.assertTrue(gate.install_interrupt(cpu, HOOK_INTR, fallback))
        return cpu, gate, enter, events

    def test_board_service_requires_an_isolated_uncontested_edge(self):
        for isolated, force, pending, expected in (
                (1, 0, 0, 'board'), (0, 0, 0, 'general'),
                (1, 2, 0, 'general'), (1, 0, 1 << 28, 'general')):
            with self.subTest(isolated=isolated, force=force, pending=pending):
                cpu, gate, _, _ = self.make_board()
                run = gate.runner(cpu, native_pending=True)
                self.assertIsNotNone(run)
                hits = []

                def stop(kind):
                    hits.append(kind)
                    cpu.emu_stop()

                gate.install_board_service(cpu, lambda: stop('board'))
                gate.service = type(gate.service)(lambda: stop('general'))
                gate.executed = gate.deadline = 1
                gate.isolated_board = isolated
                gate.force = force
                gate.pending_status = pending
                cpu.emu_start(0x1001, 0x1002)
                self.assertEqual(hits, [expected])

    def test_active_sprites_preserve_order_and_attributes(self):
        cpu, gate, _, _ = self.make_board()
        active = gate.compositor().active_sprites
        for enabled in ((), (0, 3, 5, 255), range(256)):
            records = [struct.pack("<4H", i, 2, 3, 0xffff if i in enabled else 0x7fff)
                       for i in range(256)]
            self.assertEqual(active(bytearray(b''.join(records))),
                             b''.join(records[i] for i in enabled))

    def test_party_idle_only_when_no_task_waits(self):
        cpu, gate, _, _ = self.make_board()
        cpu.mem_map(0x6000, 0x1000)
        cpu.mem_write(0x6258, b'\x00\xbf')
        cpu.mem_map(0x30000000, 0x10000)
        for enabled, deleted, ready, expected in (
                (0, 0, 1, 1), (1, 1, 1, 1), (1, 0, 2, 1), (1, 0, 1, 100)):
            gate.party_idle = enabled
            gate.executed, gate.deadline = 0, 100
            cpu.mem_write(0x300012e8, struct.pack('<I', deleted))
            cpu.mem_write(0x3000e978, struct.pack('<I', ready))
            cpu.emu_start(0x6259, 0x625a)
            self.assertEqual(gate.executed, expected)

    def test_native_affine_matches_scalar(self):
        from ppu import NativeComposition, draw_sprite, SPRITE_AFFINE_TABLE
        from unittest.mock import Mock
        cpu, gate, _, _ = self.make_board()
        compose = gate.compositor()
        self.assertTrue(hasattr(gate.library, 'pix_affine_runs'))
        palette = bytes(range(256))*2
        memory = Mock()
        for matrix in ((256,0,0,256,0,0), (0,-256,256,0,2047,0),
                       (124,-71,62,132,90,-1024), (-32768,1,1,32767,2**31-1,-2**31)):
            memory.mem_read.side_effect = lambda addr, size: (
                struct.pack('<4h2i', *matrix) if addr == SPRITE_AFFINE_TABLE
                else bytes((i*59+13)&255 for i in range(size)))
            for mode in (0, 1, 3):
                for flags in (0, 0x14, 0x4028, 0x403c):
                    for x, y in ((0,0), (960,64), (63,961)):
                        descriptor = (0, x, y, 0x80 | mode | flags)
                        native = NativeComposition(0, 8, compose)
                        scalar = NativeComposition(0, 8, lambda *args: compose(*args))
                        for target in (native, scalar):
                            draw_sprite(memory, target, 0x30000000, palette, descriptor)
                        self.assertEqual(native.runs, scalar.runs)

    def test_native_sprite_runs(self):
        from ppu import NativeComposition, paint_row
        from sprites import decode_rows
        cpu, gate, _, _ = self.make_board()
        compose = gate.compositor()
        for bits in (2, 4, 8):
            colors = b''.join(struct.pack('<H', (i * 773 & 0x7fff) if i % 3 else 0x8000)
                              for i in range(1 << bits))
            for w, h, x, y in ((8, 8, 0, 0), (32, 16, -7, -5),
                               (16, 32, 122, 114), (256, 256, -75, -24)):
                data = bytes((i * 59 + 13) & 255 for i in range(w*h*bits//8))
                rows = decode_rows(data, colors, w, h, bits)
                for flags in (0, 4, 8, 12, 0x400c):
                    target = NativeComposition(0, 8, compose)
                    for dy in range(max(0, -y), min(h, 128-y)):
                        row = rows[h-1-dy if flags & 8 else dy]
                        paint_row(target, row, x, y+dy, w, flags & 4, flags & 0x4000, True)
                    actual = compose.sprite_runs(data, colors, x, y, w, h, bits, flags)
                    self.assertEqual(compose(0, 8, actual), target.pixels)
        self.assertIsNone(compose.sprite_runs(b'', b'', 0, 0, 8, 8, 2, 0))

    def test_native_gpio_and_shutter(self):
        from boot_probe import map_gpio, PERIPHERAL_ALIAS, PERIPHERAL_BASE
        from touch import TouchInput, TOUCH_PORT, SHUTTER_STATUS
        cpu, gate, _, _ = self.make_board()
        cpu.mem_map(0x45000000, 4096)
        self.assertTrue(map_gpio(cpu, TouchInput([]), gate, 0x8000))
        alias = PERIPHERAL_ALIAS + (TOUCH_PORT - PERIPHERAL_BASE) * 32
        cpu.mem_write(TOUCH_PORT, b"\x80")
        for mask in (0, 1, 2, 4, 7, 8, 0):
            gate.buttons = mask
            for bit in range(3):
                self.assertEqual(cpu.mem_read(alias + bit*4, 4),
                                 struct.pack("<I", (mask >> bit) & 1))
            cpu.mem_write(0x1000, b"\x08\x68")  # ldr r0, [r1]
            cpu.reg_write(arm.REG_R1, SHUTTER_STATUS)
            gate.deadline = 100
            cpu.emu_start(0x1001, 0x1002)
            self.assertEqual(cpu.reg_read(arm.REG_R0), 0 if mask & 8 else 0x8000)
        self.assertEqual(gate.touch_reads, 6)
        cpu.mem_write(alias + 12, struct.pack("<I", 1))
        self.assertEqual(cpu.mem_read(TOUCH_PORT, 1), b"\x88")

    def test_live_contacts_between_ticks(self):
        import io
        from qt_session import QtSession
        from boot_probe import map_gpio, PERIPHERAL_ALIAS, PERIPHERAL_BASE
        from touch import TouchInput, TOUCH_PORT
        cpu, gate, _, _ = self.make_board()
        cpu.mem_map(0x45000000, 4096)
        self.assertTrue(map_gpio(cpu, TouchInput([]), gate, 0x8000))
        alias = PERIPHERAL_ALIAS + (TOUCH_PORT - PERIPHERAL_BASE) * 32
        session = QtSession(None, io.BytesIO())
        session.bind_pads(gate.pad_writer())
        def levels():
            return sum(cpu.mem_read(alias + 4*i, 4)[0] << i for i in range(3))
        for mask in (1, 7, 5, 4, 0):
            session.touch_mask = mask
            self.assertEqual(levels(), mask)
        session.presses.put(1)
        session.touch_mask = 9
        gate.buttons = session.sample_inputs(1)
        self.assertEqual(gate.buttons, 10)
        self.assertEqual(levels(), 3)
        session.touch_mask = 0
        self.assertEqual(levels(), 2)
        gate.buttons = session.sample_inputs(81)
        self.assertEqual(levels(), 0)
        session.queue_swipe(2)
        gate.buttons = session.sample_inputs(82)
        self.assertEqual(levels(), 7)
        gate.buttons = session.sample_inputs(722)
        session.touch_mask = 5
        session.start_replay(1000)
        self.assertEqual(levels(), 0)

    def test_native_icsr_pending(self):
        from pix_cpu import HOOK_MEM_WRITE
        cpu, gate, _, _ = self.make_board()
        self.assertTrue(gate.install_icsr_read(cpu, HOOK_MEM_WRITE, write=True))
        gate.deadline = 100
        cpu.mem_write(0x1000, b"\x08\x60")  # str r0, [r1]
        cpu.reg_write(arm.REG_R1, 0xe000ed04)
        for bits, expected in ((0x14, 0x14), (8, 4), (2, 0), (0x1e, 0x14)):
            gate.force = 0
            cpu.reg_write(arm.REG_R0, bits << 24)
            cpu.emu_start(0x1001, 0x1002)
            self.assertEqual(gate.pending_status, expected << 24)
            self.assertEqual(gate.force, 2)

    def test_scanout_validation_tracks_every_sample(self):
        import ctypes
        from unittest.mock import patch
        from graphics import GRAPHICS_RAM
        from ppu import PpuFrameCache
        cpu, gate, _, _ = self.make_board()
        external = ctypes.create_string_buffer(64)
        vram = ctypes.create_string_buffer(32)
        validator = gate.scanout_validator()
        self.assertIsNotNone(validator)
        cache = PpuFrameCache(cpu, external, vram, validator)

        def draw(reader, text, swap):
            return (reader.mem_read(0x30000000, 32), reader.mem_read(0x30000010, 48),
                    reader.mem_read(GRAPHICS_RAM + 8, 24), reader.mem_read(0x1000, 4))

        with patch("ppu.ppu_pixels", side_effect=draw):
            first = cache.render(None, False)
            self.assertIs(cache.render(None, False), first)
            vram[7] = 4
            self.assertIs(cache.render(None, False), first)
            external[63] = 1
            second = cache.render(None, False)
            self.assertNotEqual(first, second)
            self.assertIs(cache.render(None, False), second)
            vram[8] = 2
            third = cache.render(None, False)
            self.assertNotEqual(second, third)
            cpu.mem_write(0x1003, b'\x11')
            self.assertNotEqual(cache.render(None, False), third)

    def test_scanout_tracks_register_and_ram_changes(self):
        import ctypes
        from graphics import GRAPHICS_REGISTERS
        from ppu import PpuFrameCache
        cpu, gate, _, _ = self.make_board()
        cpu.mem_map(GRAPHICS_REGISTERS, 4096)
        bank = ctypes.create_string_buffer(12)
        cache = PpuFrameCache(cpu, bank, validator=gate.scanout_validator(cpu))
        cache.mem_read(GRAPHICS_REGISTERS, 244)
        cache.mem_read(0x30000000, 12)
        self.assertTrue(cache.unchanged(None, False))
        for offset in (0, 0x74, 0xf3):
            cpu.mem_write(GRAPHICS_REGISTERS + offset, b'\x11')
            self.assertFalse(cache.unchanged(None, False))
            cpu.mem_write(GRAPHICS_REGISTERS + offset, b'\0')
        self.assertTrue(cache.unchanged(None, False))
        bank[11] = 9
        self.assertFalse(cache.unchanged(None, False))
        bank[11] = 0
        self.assertFalse(cache.unchanged(None, True))
        self.assertFalse(cache.unchanged((b'new',), False))

    def test_native_composition_matches_layers(self):
        from ppu import Composition, NativeComposition, FRAME_SIZE
        cpu, gate, _, _ = self.make_board()
        compose = gate.compositor()
        self.assertIsNotNone(compose)
        for alpha in (0, 1, 7, 8, 15, 16):
            reference = Composition([0x1234] * FRAME_SIZE, alpha)
            native = NativeComposition(0x1234, alpha, compose)
            for start, n, blend, sprite in ((0, 128, False, False), (10, 87, True, False),
                                            (33, 54, True, True), (20, 72, True, True),
                                            (40, 35, True, False), (56, 90, True, True),
                                            (FRAME_SIZE-8, 8, True, False)):
                pixels = tuple((start + i*20183) & 65535 for i in range(n))
                for target in (native, reference):
                    target.span(start, pixels, blend, sprite)
                self.assertEqual(native.pixels, reference.pixels)
        for bad in (b'\0', struct.pack('<HHH', FRAME_SIZE, 1, 0), struct.pack('<HH', 0, 2)):
            with self.assertRaises(ValueError):
                compose(0, 8, bad)

    def test_native_brightness_matches_panel(self):
        from brightness import apply_brightness
        from graphics import GRAPHICS_REGISTERS
        cpu, gate, _, _ = self.make_board()
        cpu.mem_map(GRAPHICS_REGISTERS, 4096)
        native = gate.brightness_filter()
        self.assertIsNotNone(native)
        pixels = [(i * 193) & 65535 for i in range(16384)]
        for control in (0x81, 0xaf, 0xc7, 0xee, 0xff, 0x90):
            for rect in ((5, 6, 90, 127), (127, 125, 500, 300), (4, 6, 2, 1)):
                cpu.mem_write(GRAPHICS_REGISTERS + 0x74, struct.pack("<5I", control, *rect))
                self.assertEqual(apply_brightness(cpu, pixels, native), apply_brightness(cpu, pixels))

    def test_rgb_scanout(self):
        from lcd import frame_rgb888
        cpu, gate, _, _ = self.make_board()
        convert = gate.rgb_converter(16384, frame_rgb888)
        for start in range(0, 65536, 16384):
            pixels = list(range(start, start + 16384))
            for bgr in (False, True):
                self.assertEqual(convert(pixels, bgr), frame_rgb888(pixels, bgr))

    def test_return(self):
        for vector in (14, 15):
            for process_stack in (False, True):
                with self.subTest(vector=vector, process_stack=process_stack):
                    cpu, gate, enter, events = self.make_board()
                    stack = arm.REG_PSP if process_stack else arm.REG_MSP
                    cpu.reg_write(stack, 0x3004)
                    cpu.reg_write(arm.REG_CONTROL, 2 if process_stack else 0)
                    cpu.mem_write(vector * 4, struct.pack('<I', 0x1101))
                    self.assertTrue(enter(cpu, vector))
                    gate.exception_active = vector
                    cpu.reg_write(arm.REG_R0, 42)
                    cpu.emu_start(0x1101, 0x1000, count=4)
                    self.assertEqual(events, [])
                    self.assertEqual(gate.exception_active, 0)
                    self.assertEqual(cpu.reg_read(stack), 0x3004)
                    self.assertEqual(cpu.reg_read(arm.REG_R0), 1234)
                    self.assertEqual(cpu.reg_read(arm.REG_PC), 0x1000)

    def test_camera_block_matches_reference(self):
        import random
        from camera_image import yuyv_row
        cpu, gate, _, _ = self.make_board()
        block = random.Random(94).randbytes(320 * 16 * 2)
        converted = bytearray(block)
        gate.camera_converter()(converted)
        self.assertEqual(struct.unpack("<5120H", converted), yuyv_row(block))

    def test_native_preview_slices(self):
        from camera_image import resize_yuyv
        cpu, gate, _, _ = self.make_board()
        scale = gate.camera_scaler()
        frame = bytes(range(256)) * 600
        for w, h in ((128, 216), (128, 128), (322, 242)):
            expected = resize_yuyv(frame, 320, 240, w, h)
            for first in (0, 7, h - 8):
                self.assertEqual(scale(frame, 320, 240, w, h, first, 8),
                                 expected[first*w*2:(first+8)*w*2])
        self.assertIsNone(scale(frame[:-1], 320, 240, 128, 128, 0, 8))

    def test_android_camera_bridge(self):
        from unittest.mock import Mock, patch
        import sailfish_camera as sc
        bridge = Mock()
        with patch.object(sc.c, "CDLL", return_value=bridge), \
                patch.object(sc.os, "RTLD_NOW", 2, create=True):
            bridge.android_dlopen.return_value = None
            self.assertEqual(sc.raw_preview(0), 22)
            bridge.android_dlopen.assert_called_once_with(b"libdroidmedia.so", 2)
            bridge.android_dlopen.return_value = 1
            bridge.android_dlsym.return_value = None
            with self.assertRaises(AttributeError):
                sc.raw_preview(1)
            bridge.android_dlsym.assert_called_with(1, b"droid_media_camera_disconnect")

    def test_explicit_camera_backend_and_host_free(self):
        import ctypes as c
        from unittest.mock import Mock, patch
        import sailfish_camera as sc
        bridge, host = Mock(), Mock()
        bridge.android_dlopen.return_value = 1
        block = c.create_string_buffer(b"preview-size=123x456")
        def info(out, index):
            c.cast(out, c.POINTER(c.c_int))[0] = 1
            return True
        symbols = {
            b"droid_media_camera_get_number_of_cameras": c.CFUNCTYPE(c.c_int)(lambda: 1),
            b"droid_media_camera_get_info": c.CFUNCTYPE(c.c_bool, c.c_void_p, c.c_int)(info),
            b"droid_media_camera_connect": c.CFUNCTYPE(c.c_void_p, c.c_int)(lambda n: 1),
            b"droid_media_camera_lock": c.CFUNCTYPE(c.c_bool, c.c_void_p)(lambda cam: True),
            b"droid_media_camera_get_parameters": c.CFUNCTYPE(c.c_void_p, c.c_void_p)(
                lambda cam: c.addressof(block)),
            b"droid_media_camera_set_preview_callback_flags": c.CFUNCTYPE(
                None, c.c_void_p, c.c_int)(lambda cam, flag: None),
            b"droid_media_camera_unlock": c.CFUNCTYPE(c.c_bool, c.c_void_p)(lambda cam: True),
            b"droid_media_camera_disconnect": c.CFUNCTYPE(None, c.c_void_p)(lambda cam: None),
        }
        noop = c.CFUNCTYPE(None)(lambda: None)
        bridge.android_dlsym.side_effect = lambda handle, name: c.cast(
            symbols.get(name, noop), c.c_void_p).value
        with patch.object(sc.c, "CDLL", side_effect=lambda name: bridge if name else host), \
                patch.object(sc.os, "RTLD_NOW", 2, create=True):
            self.assertEqual(sc.run(0, "raw"), 18)
        host.free.assert_called_once_with(c.addressof(block))
        bridge.android_dlopen.assert_called_once_with(b"libdroidmedia.so", 2)
        with patch.object(sc.c, "CDLL", side_effect=OSError):
            self.assertEqual(sc.run(0, "gst"), 7)
        with patch.object(sc.c, "CDLL", side_effect=[Mock(), OSError()]):
            self.assertEqual(sc.run(1, "gst"), 8)
        self.assertEqual(sc.run(1, "invalid"), 78)

    def test_android_void_initializer(self):
        import ctypes as c
        from unittest.mock import Mock, patch
        import sailfish_camera as sc
        events = []
        init = c.CFUNCTYPE(None)(lambda: events.append("init"))
        done = c.CFUNCTYPE(None)(lambda: events.append("deinit"))
        count = c.CFUNCTYPE(c.c_int)(lambda: 0)
        symbols = {b"_droid_media_init": init, b"droid_media_deinit": done,
                   b"droid_media_camera_get_number_of_cameras": count}
        def resolve(handle, name):
            if name == b"droid_media_init":
                return None  # Linux wrapper absent from Android
            return c.cast(symbols.get(name, done), c.c_void_p).value
        bridge = Mock()
        bridge.android_dlopen.return_value = 1
        bridge.android_dlsym.side_effect = resolve
        with patch.object(sc.c, "CDLL", return_value=bridge), \
                patch.object(sc.os, "RTLD_NOW", 2, create=True):
            self.assertEqual(sc.raw_preview(0), 16)
        self.assertEqual(events, ["init", "deinit"])

    def test_pendsv_write_obeys_basepri_and_deadline(self):
        from pix_cpu import HOOK_MEM_WRITE
        for mask, deadline, taken in ((0, 3, 1), (64, 2, 0), (0, 1, 0)):
            cpu, gate, _, events = self.make_board()
            run = gate.runner(cpu, native_pending=True)
            gate.install_icsr_read(cpu, HOOK_MEM_WRITE, write=True)
            gate.pend_priority = 128
            cpu.mem_write(14*4, struct.pack("<I", 0x1101))
            cpu.mem_write(0x1000, bytes.fromhex("086000bf00bf"))  # str r0,[r1], two NOPs
            cpu.reg_write(arm.REG_MSP, 0x3800)
            cpu.reg_write(arm.REG_XPSR, 1 << 24)
            cpu.reg_write(arm.REG_R0, 1 << 28)
            cpu.reg_write(arm.REG_R1, 0xe000ed04)
            cpu.reg_write(arm.REG_BASEPRI, mask)
            gate.deadline = deadline
            gate.service = type(gate.service)(cpu.emu_stop)
            self.assertEqual(run(0x1001), 0)
            self.assertEqual(events, [])
            self.assertEqual(gate.executed, deadline)
            self.assertEqual(gate.run_api.pendsv_count, taken)
            self.assertEqual(gate.pending_status, 0 if taken else 1 << 28)

    def test_isolated_systick_yields_to_competing_work(self):
        for force, pending, masked, expected in (
                (0, 0, 0, 0x1101), (2, 0, 0, 0), (0, 1 << 28, 0, 0), (0, 0, 1, 0)):
            cpu, gate, _, _ = self.make_board()
            run = gate.runner(cpu, native_pending=True)
            cpu.mem_write(15*4, struct.pack("<I", 0x1101))
            cpu.reg_write(arm.REG_MSP, 0x3800)
            cpu.reg_write(arm.REG_XPSR, 1 << 24)
            cpu.reg_write(arm.REG_PRIMASK, masked)
            gate.deadline = gate.executed = 100
            gate.force, gate.pending_status = force, pending
            gate.isolated_tick = 1
            gate.service = type(gate.service)(cpu.emu_stop)
            self.assertEqual(run(0x1001), expected)
            self.assertEqual(bool(gate.tick_taken), bool(expected))
            self.assertEqual(gate.executed, 100)

    def test_native_pendsv_returns_to_original_thread(self):
        cpu, gate, _, events = self.make_board()
        run = gate.runner(cpu, native_pending=True)
        cpu.mem_write(14*4, struct.pack("<I", 0x1101))
        cpu.reg_write(arm.REG_MSP, 0x3800)
        cpu.reg_write(arm.REG_XPSR, 1 << 24)
        gate.pending_status = 1 << 28
        gate.deadline = 0
        def service():
            if gate.pending_status:
                gate.deadline = 2
                gate.force = 1
                gate.sole_irq = gate.run_api.vector = 14
            else:
                cpu.emu_stop()
        gate.service = type(gate.service)(service)
        self.assertEqual(run(0x1001), 0)
        self.assertEqual(events, [])
        self.assertEqual(gate.run_api.pendsv_count, 1)
        self.assertEqual(gate.pending_status, 0)
        self.assertEqual(gate.exception_active, 0)
        self.assertEqual(gate.executed, 2)
        self.assertEqual(cpu.reg_read(arm.REG_MSP), 0x3800)

    def test_empty_timer_scans(self):
        def run(batch, wide, live):
            cpu, gate, _, _ = self.make_board()
            pc = 0x1000481e if wide else 0x10004798
            tail = 0x10004870 if wide else 0x100047d4
            cpu.mem_map(0x10004000, 4096)
            cpu.mem_map(0x18000000, 4096)
            cpu.mem_write(pc, bytes.fromhex("06ebc504d4f8840b18b3" if wide else "07eb8405d5f8f00ac0b1"))
            cpu.mem_write(tail, bytes.fromhex("6d1cadb2112dd2d3" if wide else "641ca4b2172cddd3"))
            cpu.reg_write(arm.REG_R6 if wide else arm.REG_R7, 0x18000000)
            if live:
                addr = 0x18000000 + (0xb84 + live*8 if wide else 0xaf0 + live*4)
                cpu.mem_write(addr, struct.pack("<I", 1))
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.deadline = 500
            cpu.emu_start(pc | 1, pc+10 if live else tail+8)
            return (gate.executed, [cpu.reg_read(arm.REG_R0+i) for i in range(8)],
                    cpu.reg_read(arm.REG_XPSR))
        for wide in (False, True):
            for live in (None, 1, 8, 16):
                self.assertEqual(run(True, wide, live), run(False, wide, live))

    def test_i2c_native_transactions(self):
        from pix_cpu import HOOK_MEM_READ, HOOK_MEM_WRITE
        from i2c import map_controller
        from camera import CameraSensor

        def run(native):
            cpu, gate, _, _ = self.make_board()
            base = 0x40010000
            sensor = CameraSensor()
            map_controller(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, base, sensor,
                           gate if native else None)
            cpu.mem_write(0x1000, b'\x08\x60')  # STR R0, [R1]
            addr = sensor.ADDRESS << 1
            trace = []
            for offset, value in ((0, 32), (8, addr ^ 2), (8, 3), (0, 16),
                                  (0, 32), (8, addr), (8, 5), (8, 213),
                                  (0, 32), (8, addr), (8, 5), (0, 32),
                                  (8, addr | 1), (0, 4), (0, 2), (0, 16)):
                cpu.reg_write(arm.REG_R1, base + offset)
                cpu.reg_write(arm.REG_R0, value)
                cpu.emu_start(0x1001, 0x1002)
                trace.append(struct.unpack("<4I", cpu.mem_read(base, 16)))
            return trace

        actual = run(True)
        self.assertEqual(actual, run(False))
        self.assertEqual(actual[1][1], 0x24)
        self.assertEqual(actual[-3][3], 213)

    def test_display_status_native(self):
        from graphics import GraphicsMemory, GRAPHICS_REGISTERS, DISPLAY_INTERRUPT_STATUS
        from pix_cpu import HOOK_MEM_READ, HOOK_MEM_WRITE
        cpu, gate, _, _ = self.make_board()
        cpu.mem_map(GRAPHICS_REGISTERS, 4096)
        display = GraphicsMemory(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, gate=gate)
        cpu.mem_write(0x1000, b'\x08\x68')  # LDR R0, [R1]
        cpu.reg_write(arm.REG_R1, DISPLAY_INTERRUPT_STATUS)
        for flags in range(8):
            display.in_blank = bool(flags & 4)
            display.refresh_pending = bool(flags & 2)
            display.hblank_pending = bool(flags & 1)
            cpu.emu_start(0x1001, 0x1002)
            self.assertEqual(cpu.reg_read(arm.REG_R0), (2 if flags & 6 else 0) | (flags & 1))

    def test_panel_wait_matches_scalar_at_each_instruction(self):
        from graphics import GraphicsMemory, GRAPHICS_REGISTERS, DISPLAY_INTERRUPT_STATUS
        from pix_cpu import HOOK_MEM_READ, HOOK_MEM_WRITE

        def run(batch, blank, offset, poll=False, changed=False):
            cpu, gate, _, _ = self.make_board()
            cpu.mem_map(GRAPHICS_REGISTERS, 4096)
            display = GraphicsMemory(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, gate=gate)
            display.in_blank = blank
            display.hblank_pending = True
            cpu.mem_map(0x9000, 4096)
            cpu.mem_map(0x10068000, 4096)
            cpu.mem_write(0xd4a, bytes.fromhex("08f00cfd0028fbd108f008fd0028fbd0"))
            cpu.mem_write(0x9766, bytes.fromhex("48f2a54cc1f2060c6047"))
            cpu.mem_write(0x100684a4, bytes.fromhex("0249086ac0f340007047000094000540"))
            if changed:
                # Same executable path, different padding in the checked image.
                cpu.mem_write(0x100684ae, b'\x01')
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.on_service = lambda core, *_: core.emu_stop()
            gate.poll_window = poll
            gate.executed = 16384 - offset if poll else 0
            gate.deadline = 18000 if poll else offset
            cpu.emu_start(0xd4b if blank else 0xd53, 0xd5a, count=256)
            regs = [arm.REG_R0 + i for i in range(13)]
            regs.extend([arm.REG_LR, arm.REG_PC, arm.REG_XPSR])
            return (gate.executed, [cpu.reg_read(reg) for reg in regs],
                    cpu.mem_read(DISPLAY_INTERRUPT_STATUS, 4)), gate.display_port.display_passes

        for blank in (False, True):
            for offset in range(70, 80):
                with self.subTest(blank=blank, offset=offset):
                    fast, passes = run(True, blank, offset)
                    self.assertGreater(passes, 0)
                    self.assertEqual(fast, run(False, blank, offset)[0])
        self.assertEqual(run(True, False, 73, poll=True)[0],
                         run(False, False, 73, poll=True)[0])
        self.assertEqual(run(True, False, 73, changed=True)[1], 0)

    def test_i2c_command_read(self):
        from pix_cpu import HOOK_MEM_READ, HOOK_MEM_WRITE
        from i2c import map_controller
        def run(native, opcode):
            cpu, gate, _, _ = self.make_board()
            base = 0x40010000
            map_controller(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, base, None,
                           gate if native else None)
            cpu.mem_write(base, b'\xff\xa5\x55\x80')
            cpu.reg_write(arm.REG_R1, base)
            cpu.mem_write(0x1000, opcode)
            cpu.emu_start(0x1001, 0x1002)
            return cpu.reg_read(arm.REG_R0), cpu.mem_read(base, 4)
        for opcode in (b'\x08\x68', b'\x08\x88', b'\x08\x78'):
            self.assertEqual(run(True, opcode), run(False, opcode))
        self.assertEqual(run(True, b'\x08\x68')[0], 0x8055a5c9)

    def test_conditional_fill_boundaries(self):
        def run(batch, deadline, length):
            cpu, gate, _, _ = self.make_board()
            gate.runner(cpu)
            cpu.mem_map(0x7000, 4096)
            cpu.mem_map(0x18000000, 4096)
            cpu.mem_write(0x7af0, bytes.fromhex("203922bfa0e80c50a0e80c50b1f12001bff4f7af"))
            cpu.reg_write(arm.REG_R0, 0x18000000)
            cpu.reg_write(arm.REG_R1, length)
            regs = (arm.REG_R2, arm.REG_R3, arm.REG_R12, arm.REG_LR)
            for i, reg in enumerate(regs):
                cpu.reg_write(reg, 0x50403020+i)
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.deadline = deadline
            gate.service = type(gate.service)(cpu.emu_stop)
            cpu.emu_start(0x7af1, 0x7b04)
            return (gate.executed, cpu.mem_read(0x18000000, 4096),
                    [cpu.reg_read(arm.REG_R0+i) for i in range(4)],
                    cpu.reg_read(arm.REG_XPSR), cpu.reg_read(arm.REG_PC))
        for args in ((12, 24), (15, 64), (43, 1024), (170, 2048), (500, 2063)):
            self.assertEqual(run(True, *args), run(False, *args))

    def test_row_copy_boundaries(self):
        def run(batch, deadline, start, length):
            cpu, gate, _, _ = self.make_board()
            pc = 0x1003d4fe
            cpu.mem_map(0x1003d000, 4096)
            cpu.mem_write(pc, bytes.fromhex("51f8234040f823405b1cb3eb920ff7d3"))
            cpu.mem_map(0x18000000, 4096)
            cpu.mem_map(0x30000000, 4096)
            cpu.mem_write(0x18000000, bytes(range(256)))
            for i, value in enumerate((0x30000000, 0x18000000, length, 0)):
                cpu.reg_write(arm.REG_R0+i, value)
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.poll_window = 1
            gate.executed = start
            gate.deadline = start + deadline
            gate.service = type(gate.service)(cpu.emu_stop)
            cpu.emu_start(pc | 1, pc+16)
            return (gate.executed, cpu.mem_read(0x30000000, 256),
                    [cpu.reg_read(arm.REG_R0+i) for i in range(5)],
                    cpu.reg_read(arm.REG_XPSR), cpu.reg_read(arm.REG_PC))
        for args in ((10, 1, 256), (161, 1, 256), (330, 1, 256),
                     (330, 16302, 256), (330, 1, 128)):
            self.assertEqual(run(True, *args), run(False, *args))

    def test_palette_boundary(self):
        def run(batch, deadline, attributes=False, pending=False):
            cpu, gate, _, _ = self.make_board()
            pc = 0x100460e6 if attributes else 0x10046104
            cpu.mem_map(0x10046000, 4096)
            cpu.mem_write(pc, bytes.fromhex("31f8026b20f8026b921c9a42f8d3" if attributes
                                            else "30f8026b22f8026b891c9942f8d3"))
            cpu.mem_map(0x18010000, 0x3000)
            cpu.mem_map(0x40054000, 0x4000)
            cpu.mem_write(0x1801002c, bytes(range(256))*44)
            regs = ((0x40056800, 0x1801002c, 0, 3072) if attributes
                    else (0x18010c2c, 0, 0x40054800, 8192))
            if pending:
                gate.exception_active = 15
                gate.force = 1
            for i, value in enumerate(regs):
                cpu.reg_write(arm.REG_R0+i, value)
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.deadline = deadline
            gate.service = type(gate.service)(cpu.emu_stop)
            cpu.emu_start(pc | 1, pc+14)
            return (gate.executed, cpu.mem_read(0x40054800, 11264),
                    [cpu.reg_read(arm.REG_R0+i) for i in range(7)],
                    cpu.reg_read(arm.REG_XPSR), cpu.reg_read(arm.REG_PC))
        for deadline in (9, 10, 1027, 20500):
            for attributes in (True, False):
                for pending in (True, False):
                    self.assertEqual(run(True, deadline, attributes, pending),
                                     run(False, deadline, attributes, pending))

    def test_native_irq_restart_and_budget(self):
        cpu, gate, _, _ = self.make_board()
        run = gate.runner(cpu)
        cpu.mem_write(4*15, struct.pack("<I", 0x1101))
        cpu.reg_write(arm.REG_MSP, 0x3800)
        cpu.reg_write(arm.REG_XPSR, 1 << 24)
        def service():
            if gate.executed == 0:
                gate.run_api.vector = 15
            else:
                cpu.emu_stop()
        gate.service = type(gate.service)(service)
        gate.deadline = 0
        self.assertEqual(run(0x1001), 0x1101)
        self.assertEqual(gate.executed, 0)
        self.assertEqual(cpu.reg_read(arm.REG_MSP), 0x37e0)
        gate.executed = 1
        self.assertEqual(run(0x1101), 0)
        self.assertEqual(gate.run_api.vector, 0)

    def test_raw_preview(self):
        from sailfish_camera import pack_nv21
        for w, h in ((320, 240), (640, 480)):
            frame = bytes(range(256)) * (w*h*3//512)
            packed = pack_nv21(frame, w, h)
            self.assertEqual(len(packed), 153600)
            step = w // 320
            for y in (0, 1, 239):
                for x in (0, 318):
                    dest = y*640 + 2*x
                    start = (y*w + x)*step
                    uv = w*h + (y*step//2)*w + x*step
                    self.assertEqual(packed[dest:dest+4],
                                     bytes((frame[start], frame[uv+1], frame[start+step], frame[uv])))
        with self.assertRaises(ValueError):
            pack_nv21(b"", 640, 480)

    def test_lens_pipeline(self):
        from sailfish_camera import pipeline
        for index in (0, 1):
            desc = pipeline(index)
            self.assertIn("camera-device=%d " % index, desc)
            self.assertIn("cam.imgsrc ! fakesink", desc)
            self.assertIn("cam.vfsrc !", desc)
            self.assertIn("format=YUY2,width=320,height=240", desc)
        with self.assertRaises(ValueError):
            pipeline(2)

    def test_native_loops_match_scalar(self):
        def run(batch, pc, code, regs):
            cpu, gate, _, _ = self.make_board()
            if pc > 0x4000:
                cpu.mem_map(pc & ~4095, 4096)
            cpu.mem_write(pc, code)
            cpu.mem_map(0x30000000, 0x4000)
            cpu.mem_write(0x30000000, bytes(range(256))*64)
            for i, value in enumerate(regs):
                cpu.reg_write(arm.REG_R0 + i, value)
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.deadline = 1000000
            gate.executed = 16200
            cpu.emu_start(pc | 1, pc+len(code))
            return (gate.executed, cpu.mem_read(0x30000000, 0x4000),
                    [cpu.reg_read(arm.REG_R0+i) for i in range(7)],
                    cpu.reg_read(arm.REG_XPSR))
        for pc, code, regs in [
                (0x1003d036, bytes.fromhex("ea5c50400022c60702d084ea500000e04008521c12b2082af5db5b1c1bb28b42eedb"),
                 [0xffff, 333, 0, 3, 0xa001, 0x30000000, 0]),
                (0x1fc, bytes.fromhex("103a28bf78c1fbd8"), [0, 0x30000000, 4096, 0, 0, 0, 0])]:
            self.assertEqual(run(True, pc, code, regs), run(False, pc, code, regs))

    def test_pixel_loop_matches_scalar_cpu(self):
        def run(batch, start):
            cpu, gate, _, _ = self.make_board()
            pc = 0x10045d58
            cpu.mem_map(pc & ~4095, 4096)
            cpu.mem_write(pc, bytes.fromhex("e26852f820201a4041f82020401cb042f6db"))
            cpu.mem_map(0x30000000, 0x4000)
            cpu.mem_write(0x3000000c, struct.pack("<I", 0x30001000))
            cpu.mem_write(0x30001000, bytes(range(256))*16)
            for reg, value in ((0,0), (1,0x30002000), (3,0xf7def7de),
                               (4,0x30000000), (6,1024)):
                cpu.reg_write(arm.REG_R0 + reg, value)
            if batch:
                gate.install_fast_paths(cpu, {})
            gate.executed = start
            gate.deadline = start + 8000
            gate.poll_window = bool(start)
            gate.service = type(gate.service)(cpu.emu_stop)
            cpu.emu_start(pc | 1, pc+18)
            return (gate.executed, cpu.mem_read(0x30002000, 4096),
                    [cpu.reg_read(r) for r in (arm.REG_R0, arm.REG_R2, arm.REG_XPSR)])
        for start in (0, 16200, 16383):
            self.assertEqual(run(True, start), run(False, start))

    def test_svc_fallback(self):
        cpu, gate, _, events = self.make_board()
        cpu.mem_write(0x1000, b'\x00\xdf')
        cpu.emu_start(0x1001, 0x1002, count=2)
        self.assertEqual(events, [2])


if __name__ == '__main__':
    unittest.main()

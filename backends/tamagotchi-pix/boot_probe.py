# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute the first-stage Thumb firmware from a Sonix Tamagotchi Pix dump."""

import argparse
import ctypes
import gc
import hashlib
import struct
import sys
import zipfile
from collections import deque
from datetime import datetime
from pathlib import Path

from adc import ADC_CONTROL, ADC_IRQ, BatteryAdc
from brightness import apply_brightness
from dma import CopyDma, in_memory
from feed_assets import install_food_bank
from camera import (CAMERA_FRAME_IRQ, CAMERA_LINE_IRQ, LINE_RATE_HZ,
                    SCALER_INPUT_IRQ, SCALER_OUTPUT_IRQ, Camera)
from camera_image import image_source, test_pattern
from clock_domains import DEFAULT_CLOCK_HZ, ClockDomains, ceil_div
from graphics import (DISPLAY_INTERRUPT_ENABLE, DISPLAY_IRQ, GRAPHICS_REGISTERS,
                      HBLANK_IRQ, GraphicsMemory)
from instruction_gate import InstructionGate
from i2c import DEFAULT_TIME, map_i2c
from jpeg import DECODER_IRQS, ENCODER_END_IRQ, ENCODER_IRQS, JPEG_DECODER, JPEG_ENCODER, JpegRegisters
from jpeg_stream import stored_scan_header
from pwm_audio import PwmAudio, SAMPLE_RATE
from lcd import PANEL_WIDTH, PANEL_HEIGHT, LCD_CONTROL, LCD_DATA, ColorLcd, frame_rgb888, save_rgb_png
from ppu import PpuFrameCache, Text3Scanout, ppu_pixels
from save_store import SaveStore
from spi_flash import SAVE_SIZE, SECTOR_SIZE, SaveFlash
from touch import SHUTTER_RELEASED, SHUTTER_STATUS, TouchInput, parse_tap

FLASH_BASE = 0x60000000
FLASH_SIZE = 8 * 1024 * 1024
PRAM_SIZE = 64 * 1024
XIP_BASE = 0x10000000
SRAM_BASE = 0x18000000
SRAM_SIZE = 256 * 1024
KNOWN_SHA1 = "bd5510a38cd4b293bc89bced99718d2998c5b893"
WAVE2_SHA1 = "ecf0710840136e5087ee93b6ab22eac9f9da26a6"
PARTY_SHA1 = "4c56e84ee96d38ac858608aa75a082fa5109c895"
REVISIONS = {KNOWN_SHA1: "MAME tamapix", WAVE2_SHA1: "Pix Wave 2 v3",
             PARTY_SHA1: "Pix Party"}
POWER_OFF = object()
GPIO_BASE = 0x40018000
GPIO_END = 0x4001d000
PERIPHERAL_BASE = 0x40000000
PERIPHERAL_ALIAS = 0x42000000
DISPLAY_VECTOR = 16 + DISPLAY_IRQ
HBLANK_VECTOR = 16 + HBLANK_IRQ
ADC_VECTOR = 16 + ADC_IRQ
CAMERA_FRAME_VECTOR = 16 + CAMERA_FRAME_IRQ
CAMERA_LINE_VECTOR = 16 + CAMERA_LINE_IRQ
SCALER_VECTORS = (16 + SCALER_INPUT_IRQ, 16 + SCALER_OUTPUT_IRQ)
JPEG_IRQS = ENCODER_IRQS + DECODER_IRQS + (ENCODER_END_IRQ,)
JPEG_VECTORS = tuple(16 + irq for irq in JPEG_IRQS)
JPEG_IRQ_MASK = sum(1 << irq for irq in JPEG_IRQS)
NVIC_ENABLE = 0xe000e100
NVIC_DISABLE = 0xe000e180
NVIC_SET_PENDING = 0xe000e200
NVIC_CLEAR_PENDING = 0xe000e280
NVIC_BANKS = (NVIC_ENABLE, NVIC_DISABLE, NVIC_SET_PENDING, NVIC_CLEAR_PENDING)
NVIC_PRIORITY = 0xe000e400
SYSTEM_PRIORITY = 0xe000ed18


def store_priority(priorities, address, size, value):
    # SHPR1..3 cover exceptions 4..15, above the external NVIC priority bank.
    # A word write to SHPR3 sets PendSV and SysTick in its upper two bytes.
    if SYSTEM_PRIORITY <= address < SYSTEM_PRIORITY + 12:
        vector = 4 + address - SYSTEM_PRIORITY
        limit = 16
    elif NVIC_PRIORITY <= address < NVIC_PRIORITY + 64:
        vector = 16 + address - NVIC_PRIORITY
        limit = 80
    else:
        return
    count = min(size, limit - vector)
    priorities[vector:vector + count] = (value & ((1 << (8 * count)) - 1)).to_bytes(count, "little")


def map_gpio(cpu, touch, gate=None, board_status=0):
    """Share GPIO register storage between ordinary and bit-band accesses."""
    from pix_cpu import HOOK_MEM_READ
    cpu.mem_map(GPIO_BASE, GPIO_END - GPIO_BASE)
    alias_base = PERIPHERAL_ALIAS + (GPIO_BASE - PERIPHERAL_BASE) * 32
    if gate is not None and gate.install_inputs(cpu, HOOK_MEM_READ, alias_base,
                                               (GPIO_END - GPIO_BASE) * 32, board_status):
        gate.buttons = touch.active
        return True

    def decode(offset):
        return GPIO_BASE + offset // 32, 1 << ((offset // 4) % 8)

    def read_bit(core, offset, _size, _data):
        address, mask = decode(offset)
        return int(touch.read_bit(address, mask, core.mem_read(address, 1)[0]))

    def write_bit(core, offset, _size, value, _data):
        address, mask = decode(offset)
        byte = core.mem_read(address, 1)[0] & ~mask
        core.mem_write(address, bytes([byte | (mask if value & 1 else 0)]))

    cpu.mmio_map(alias_base, (GPIO_END - GPIO_BASE) * 32,
                 read_bit, None, write_bit, None)


def read_flash(path):
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as archive:
            entries = [entry for entry in archive.infolist()
                       if entry.filename == "25q64.u5"]
            if len(entries) != 1 or entries[0].file_size != FLASH_SIZE:
                raise ValueError("ZIP must contain exactly one 8 MiB 25q64.u5 entry")
            return archive.read(entries[0])

    with path.open("rb") as stream:
        return stream.read(FLASH_SIZE + 1)


def boot_image(flash):
    if len(flash) != FLASH_SIZE or not flash.startswith(b"SNC7320A"):
        raise ValueError("expected an 8 MiB Sonix SNC7320A SPI flash image")

    source, size = struct.unpack_from("<II", flash, 0x10)
    offset = source - FLASH_BASE
    if size != PRAM_SIZE or not 0 <= offset < len(flash) - size - SAVE_SIZE:
        raise ValueError("unsupported Sonix first-stage image layout")

    image = flash[offset:offset + size]
    sp, reset = struct.unpack_from("<II", image)
    if sp % 8 or not SRAM_BASE < sp <= SRAM_BASE + SRAM_SIZE:
        raise ValueError("initial stack pointer is outside the expected Sonix SRAM")
    if not reset & 1 or not 8 <= (reset & ~1) < size:
        raise ValueError("reset vector must point to Thumb code in the boot image")
    return image, offset + size, sp, reset



def create_cpu():
    from pix_cpu import Cpu
    return Cpu()


def run_boot(flash, image, xip_offset, sp, reset, budget, trace_mmio, board_status,
             snapshot, sprite_preview, systick_speed, taps, rtc_start, save_store, window=None,
             *, audio_sink=None, camera_source=test_pattern,
             cpu_hz=DEFAULT_CLOCK_HZ, timer_hz=DEFAULT_CLOCK_HZ,
             active_clock=None):
    from pix_cpu import (
        HOOK_CODE, HOOK_INTR, HOOK_MEM_INVALID,
        HOOK_MEM_READ, HOOK_MEM_WRITE, MEM_READ,
        PROT_EXEC, PROT_READ, PROT_WRITE, CpuError,
    )
    from pix_cpu import (
        REG_BASEPRI, REG_CONTROL, REG_FAULTMASK, REG_LR,
        REG_MSP, REG_PC, REG_PRIMASK, REG_PSP,
        REG_R0, REG_R1, REG_R2,
        REG_R3, REG_R4, REG_R5, REG_R6, REG_R12,
        REG_SP, REG_XPSR,
    )

    cpu = create_cpu()
    cpu.mem_map(0, PRAM_SIZE)
    cpu.mem_write(0, image)
    sram = ctypes.create_string_buffer(SRAM_SIZE)
    cpu.mem_map_ptr(SRAM_BASE, SRAM_SIZE, 7, ctypes.addressof(sram))
    external = ctypes.create_string_buffer(8 * 1024 * 1024)
    cpu.mem_map_ptr(0x30000000, len(external), PROT_READ | PROT_WRITE | PROT_EXEC,
                    ctypes.addressof(external))
    cpu.mem_map(FLASH_BASE, FLASH_SIZE, PROT_READ)
    cpu.mem_write(FLASH_BASE, flash)
    # The first-stage firmware jumps into this shifted executable flash window.
    xip_size = (len(flash) - xip_offset + 0xfff) & ~0xfff
    # NOR data updates must not toggle a flash region's read-only flag while
    # a guest memory hook is running. Keep the executable alias backed by RAM
    # owned by the worker, with guest writes still disabled.
    xip = ctypes.create_string_buffer(flash[xip_offset:], xip_size)
    xip_data = memoryview(xip).cast("B")
    cpu.mem_map_ptr(XIP_BASE, xip_size, PROT_READ | PROT_EXEC, ctypes.addressof(xip))
    gate = InstructionGate.install(cpu, HOOK_CODE, None, window is not None)
    board = None
    if (window is not None and gate is not None and hasattr(gate.library, "pix_board_init")
            and not trace_mmio and snapshot is None and sprite_preview is None
            and hashlib.sha1(flash).hexdigest() in REVISIONS):
        from native_board import NativeBoard, Nor, Clock, ImageHost
        from i2c import ClockRegisters
        saves = Nor(cpu, xip, xip_offset)
        rtc = Clock()
        rtc.lib = gate.library
        initial = datetime.now() if (getattr(window, "device_sync", False)
                                    and save_store is not None and not save_store.loaded) else DEFAULT_TIME
        rtc.registers[:] = ClockRegisters(rtc_start or initial).registers
        board = NativeBoard(cpu, gate, sram, external, rtc, saves, budget, cpu_hz, systick_speed,
                            timer_hz, xip_size, hashlib.sha1(flash).hexdigest() == PARTY_SHA1)
    if board is None:
        saves = SaveFlash(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE,
                          PROT_READ | PROT_WRITE, FLASH_BASE, FLASH_SIZE,
                          XIP_BASE + FLASH_SIZE - xip_offset - SAVE_SIZE, FLASH_BASE + xip_offset, xip_data)
    flash_sectors = save_store.load_flash(xip_offset) if save_store is not None else {}
    for offset, data in flash_sectors.items():
        address = FLASH_BASE + offset
        saves.open_sector(address)
        saves.write_bytes(address, data)
    if save_store is not None:
        saves.write_bytes(saves.save_start, save_store.payload)
        if save_store.loaded:
            print(f"Loaded Pix save from {save_store.path}")
    cpu.reg_write(REG_SP, sp)

    # Reset-time register storage. Watchdog reset timing is still unmodeled.
    cpu.mem_map(0xe000e000, 0x1000)
    cpu.mem_map(0x45000000, 0x1000)
    cpu.mem_write(SHUTTER_STATUS, struct.pack("<I", board_status))
    cpu.mem_map(0x40008000, 0x2000)
    touch = TouchInput(taps)
    touch.tick(0)

    def read_shutter(core, _access, address, size, _value, _data):
        if address == SHUTTER_STATUS and size in (2, 4):
            value, = struct.unpack("<I", core.mem_read(address, 4))
            idle = (value & ~SHUTTER_RELEASED) | (board_status & SHUTTER_RELEASED)
            status = touch.shutter_status(idle)
            core.mem_write(address, struct.pack("<I", status))

    # Register storage for the blocks touched during early task initialization.
    for base in (0x40003000, 0x40006000, GRAPHICS_REGISTERS):
        cpu.mem_map(base, 0x1000)
    audio = adc = None
    if board is None:
        audio = PwmAudio(cpu, HOOK_MEM_WRITE, audio_sink) if audio_sink is not None else None
        adc = BatteryAdc(cpu, HOOK_MEM_WRITE)
    if board is None:
        camera = Camera(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, gate=gate)
        camera.frame_source = camera_source
        camera.track_controls(HOOK_MEM_WRITE)
    revision = hashlib.sha1(flash).hexdigest()
    known_firmware = revision in REVISIONS
    party = revision == PARTY_SHA1
    if board is None:
        camera.allow_photo_placeholder = known_firmware
    dma_memory = (
        (0, PRAM_SIZE, True),
        (SRAM_BASE, SRAM_BASE + SRAM_SIZE, True),
        (0x30000000, 0x30800000, True),
        (FLASH_BASE, FLASH_BASE + FLASH_SIZE, False),
        (XIP_BASE, XIP_BASE + xip_size, False),
    )
    if board is None:
        graphics = GraphicsMemory(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, dma_memory, gate)
        if known_firmware:
            graphics.track_display_control(HOOK_MEM_WRITE)
        text3 = Text3Scanout(cpu, HOOK_MEM_WRITE)
    if board is None:
        jpeg_encoder = JpegRegisters(cpu, HOOK_MEM_WRITE, JPEG_ENCODER, "encode", 8,
                                     ENCODER_IRQS, dma_memory)
        jpeg_decoder = JpegRegisters(cpu, HOOK_MEM_WRITE, JPEG_DECODER, "decode", 10,
                                     DECODER_IRQS, dma_memory)
        jpeg_devices = (jpeg_encoder, jpeg_decoder)

    def restore_photo_header(scan):
        blocks = []
        end = None
        for address in sorted(saves.open_sectors):
            if address != end:
                blocks.append(bytearray())
            blocks[-1].extend(cpu.mem_read(address, SECTOR_SIZE))
            end = address + SECTOR_SIZE
        return stored_scan_header(blocks, scan)

    if board:
        jpeg_devices = ()
        images = ImageHost(board.lib, cpu, dma_memory, restore_photo_header, camera_source, window)
    else:
        jpeg_decoder.find_stored_header = restore_photo_header
    if board is None:
        copy_dma = CopyDma(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, dma_memory)

    def clear_control_bit(core, address, size, mask):
        if size == 4:
            value = struct.unpack("<I", core.mem_read(address, 4))[0]
            if value & mask:
                core.mem_write(address, struct.pack("<I", value & ~mask))

    def read_timer_control(core, _access, address, size, _value, _data):
        clear_control_bit(core, address, size, 2)

    def read_command_control(core, _access, address, size, _value, _data):
        # The firmware waits for the command's busy bit to clear.
        clear_control_bit(core, address, size, 1)

    lcd_commands = deque(maxlen=32)
    lcd = ColorLcd()
    direct_pixels_shown = None

    def lcd_transfer(core, _access, _address, size, value, _data):
        if size != 4:
            return
        mode = value & 0x1f
        if mode not in (5, 7, 0x0f, 0x1f):
            return
        data = struct.unpack("<I", core.mem_read(LCD_DATA, 4))[0]
        lcd.transfer(mode, data)
        if mode == 5:
            if trace_mmio:
                lcd_commands.append((data & 0xff, []))
            return
        if lcd_commands and len(lcd_commands[-1][1]) < 16:
            lcd_commands[-1][1].append(data)

    if board is None:
        rtc = map_i2c(cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, rtc_start or DEFAULT_TIME, gate)
    if save_store is not None and rtc_start is None:
        replay = save_store.load_clock(rtc, active_clock)
        if getattr(window, "alarm_extension", None) is not None:
            rtc.registers[9:] = window.alarm_extension
            window.alarm_extension = None
        if active_clock is not None:
            window.queue_clock_gap(replay, save_store.loaded)
    saved_clock_revision = rtc.settings_revision
    if board is None:
        for base in (0x40003000, 0x40006000):
            cpu.hook_add(HOOK_MEM_READ, read_timer_control, begin=base, end=base + 3)

    executed = 0
    fault = None
    svc_count = 0
    pendsv_count = 0
    systick_count = 0
    pendsv_pending = False
    systick_pending = False
    clocks = ClockDomains(cpu_hz, timer_hz, systick_speed)
    camera_line_steps = ceil_div(cpu_hz, systick_speed * LINE_RATE_HZ)
    next_vector = None
    save_operations = 0
    enabled_irqs = 0
    adc_interrupts = 0
    jpeg_interrupts = 0
    software_pending = 0
    if board is None:
        scanout = PpuFrameCache(cpu, external, graphics.vram,
                                gate.scanout_validator(cpu) if gate is not None else None,
                                gate.compositor() if gate is not None else None)
    last_ppu_frame = last_ppu_pixels = last_ppu_bgr = last_ppu_rgb = None
    accesses = deque(maxlen=32)
    frame_registers = (REG_R0, REG_R1, REG_R2, REG_R3,
                       REG_R12, REG_LR, REG_PC, REG_XPSR)

    def enter_exception(core, vector):
        xpsr = read_cpu_word(REG_XPSR)
        vtor = struct.unpack("<I", core.mem_read(0xe000ed08, 4))[0]
        handler = struct.unpack("<I", core.mem_read(vtor + vector * 4, 4))[0]
        if not handler & 1:
            return False
        use_psp = bool(core.reg_read(REG_CONTROL) & 2)
        stack = REG_PSP if use_psp else REG_MSP
        old_sp = core.reg_read(stack)
        sp_aligned = (old_sp - 32) & ~7
        frame = [core.reg_read(reg) for reg in frame_registers]
        frame[-1] = (xpsr & ~(1 << 9)) | ((old_sp & 4) << 7)
        core.mem_write(sp_aligned, struct.pack("<8I", *frame))
        core.reg_write(stack, sp_aligned)
        core.reg_write(REG_LR, 0xfffffffd if use_psp else 0xfffffff9)
        core.reg_write(REG_XPSR, (xpsr & 0xf9000000) | vector)
        core.reg_write(REG_PC, handler)
        return True

    def return_exception(core, use_psp):
        stack = REG_PSP if use_psp else REG_MSP
        frame_sp = core.reg_read(stack)
        frame = struct.unpack("<8I", core.mem_read(frame_sp, 32))
        return_xpsr = frame[-1]
        if not return_xpsr & (1 << 24) or return_xpsr & 0x1ff:
            return False
        core.reg_write(stack, frame_sp + 32 + ((return_xpsr >> 7) & 4))
        control = core.reg_read(REG_CONTROL)
        core.reg_write(REG_XPSR, return_xpsr & ~(1 << 9))
        core.reg_write(REG_CONTROL, (control & ~2) | (2 if use_psp else 0))
        for reg, value in zip(frame_registers[:-2], frame[:-2]):
            core.reg_write(reg, value)
        core.reg_write(REG_PC, frame[-2] | 1)
        return True

    def handle_exception(core, number, _data):
        nonlocal fault, svc_count
        vector = (read_cpu_word(REG_XPSR) & 0x1ff
                  if gate is None else gate.exception_active)
        pc = read_cpu_word(REG_PC)
        if number == 2 and not vector and enter_exception(core, 11):
            if gate is not None:
                gate.exception_active = 11
            svc_count += 1
            return

        if (number == 8 and vector in (11, 14, 15, DISPLAY_VECTOR, HBLANK_VECTOR, ADC_VECTOR,
                                                CAMERA_FRAME_VECTOR, CAMERA_LINE_VECTOR,
                                                *SCALER_VECTORS, *JPEG_VECTORS)
                and pc in (0xfffffff8, 0xfffffffc)):
            if return_exception(core, pc == 0xfffffffc):
                if gate is not None:
                    gate.exception_active = 0
                    if gate.force:
                        gate.force = 2
                return

        fault = f"unsupported CPU exception {number} at 0x{pc:08x}"
        core.emu_stop()

    def complete_ppu_transfer():
        nonlocal last_ppu_frame, last_ppu_pixels, last_ppu_bgr, last_ppu_rgb
        # Snapshot before the ISR can upload sprites for the next transfer.
        if (window is None or not graphics.ppu_enabled or not lcd.display_on
                or lcd.sleeping):
            return
        swap = known_firmware and lcd.bgr
        # A duplicate scanout must not consume the first post-input frame.
        # Direct LCD writes, wake and color-mode changes still need publication.
        invalidated = False
        if (getattr(window, "speed_fix", False) and window.speed == 1
                and not window.replay_remaining and last_ppu_rgb is not None
                and (lcd.pending_scanout is last_ppu_rgb or window.presented_pixels is last_ppu_rgb)
                and lcd.bgr == last_ppu_bgr
                and scanout.frame is last_ppu_frame):
            if scanout.unchanged(text3.frame, swap):
                return
            invalidated = True
        if not window.frame_due():
            return
        frame = scanout.render(text3.frame, swap, invalidated=invalidated)
        if frame is None:
            lcd.pending_scanout = None
            window.clear_frame()
        else:
            # The scanout cache also validates the full register block,
            # including the brightness window at offsets 0x74..0x87.
            pixels = last_ppu_pixels if frame is last_ppu_frame else apply_brightness(cpu, frame, brightness_filter)
            last_ppu_frame = frame
            if lcd.bgr != last_ppu_bgr or pixels != last_ppu_pixels:
                last_ppu_rgb = convert_scanout(pixels, lcd.bgr)
                last_ppu_pixels = pixels
                last_ppu_bgr = lcd.bgr
            lcd.pending_scanout = last_ppu_rgb

    def scan_panel():
        # Panel reads completed GRAM independently of IRQ masking or return.
        pixels = lcd.pending_scanout
        if pixels is not None:
            lcd.pending_scanout = None
            window.publish_ppu_frame(pixels)

    def read_panel_snapshot(core, _address, _size, _data):
        # The firmware reads 128 × 128 RGB666 pixels from LCD GRAM three bytes
        # at a time for the shutter transition. The last scanout is the GRAM
        # contents when the PPU is disconnected for the read.
        destination = core.reg_read(REG_R4)
        row = core.reg_read(REG_R5)
        if last_ppu_pixels is None or row >= PANEL_HEIGHT or (row and not party):
            return
        # Party calls a service routine after each row. Keep those calls.
        pixels = (last_ppu_pixels[row * PANEL_WIDTH:(row + 1) * PANEL_WIDTH]
                  if party else last_ppu_pixels)
        size = len(pixels) * 2
        if not in_memory(dma_memory, destination, size, writable=True):
            return
        if last_ppu_bgr:
            pixels = [(pixel & 0x07e0) | ((pixel & 31) << 11) | (pixel >> 11)
                      for pixel in pixels]
        core.mem_write(destination, struct.pack(f"<{len(pixels)}H", *pixels))
        core.reg_write(REG_R4, destination + size)
        if not party:
            core.reg_write(REG_R5, 128)
        core.reg_write(REG_R6, 128)
        core.reg_write(REG_PC, 0x10047c0d if party else 0x1003f0db)

    def write_icsr(_cpu, _access, _address, size, value, _data):
        nonlocal pendsv_pending, systick_pending
        if size == 4:
            if value & (1 << 27):
                pendsv_pending = False
            if value & (1 << 28):
                pendsv_pending = True
            if value & (1 << 25):
                systick_pending = False
            if value & (1 << 26):
                systick_pending = True
            if native_icsr:
                gate.pending_status = (int(systick_pending) << 26) | (int(pendsv_pending) << 28)

    def write_nvic(_cpu, _access, address, size, value, _data):
        nonlocal enabled_irqs, software_pending
        if size != 4 or address & 3:
            return
        bank = address & ~7
        mask = value << ((address - bank) * 8)
        if bank == NVIC_ENABLE:
            enabled_irqs |= mask
        elif bank == NVIC_DISABLE:
            enabled_irqs &= ~mask
        elif bank == NVIC_SET_PENDING:
            software_pending |= mask
        else:
            software_pending &= ~mask
            jpeg_encoder.pending_irq &= ~mask
            jpeg_decoder.pending_irq &= ~mask

    def read_nvic(core, _access, address, size, _value, _data):
        if size != 4 or address & 3:
            return
        bank = address & ~7
        value = (enabled_irqs if bank in (NVIC_ENABLE, NVIC_DISABLE)
                 else software_pending | jpeg_encoder.pending_irq | jpeg_decoder.pending_irq)
        core.mem_write(address, struct.pack("<I", (value >> ((address - bank) * 8)) & 0xffffffff))

    def persist_save():
        nonlocal save_operations
        operations = saves.erases + saves.writes
        if save_store is None or operations == save_operations:
            return
        payload = cpu.mem_read(saves.save_start, saves.flash_end - saves.save_start)
        if save_store.save(payload):
            if active_clock is not None:
                window.clock_ready(clocks.board_ticks)
            print(f"Saved Pix data to {save_store.path}")
        if saves.dirty:
            for address in saves.dirty:
                flash_sectors[address - FLASH_BASE] = bytes(cpu.mem_read(address, SECTOR_SIZE))
            save_store.save_flash(flash_sectors)
            if board:
                ctypes.memset(saves.changed, 0, len(saves.changed))
            else:
                saves.dirty.clear()
        save_operations = operations

    def persist_clock():
        if save_store is not None and not rtc.transfer_active:
            pending = (min(2592000000, window.deferred_ticks + window.replay_remaining + window.resume_ticks)
                       if active_clock is not None else None)
            save_store.save_clock(rtc, pending)

    def save_session():
        persist_save()
        persist_clock()
        if save_store is not None:
            save_store.flush()

    def read_icsr(core, _access, address, size, _value, _data):
        if address == 0xe000ed04 and size == 4:
            active = read_cpu_word(REG_XPSR) & 0x1ff
            value = active | (int(systick_pending) << 26) | (int(pendsv_pending) << 28)
            core.mem_write(address, struct.pack("<I", value))

    def update_deadline():
        timer, board, line = clocks.timer_deadline, clocks.board_deadline, camera.line_deadline
        deadline = budget
        if board is not None and board < deadline:
            deadline = board
        if line is not None and line < deadline:
            deadline = line
        isolated = timer is not None and timer < deadline
        if isolated:
            deadline = timer
        gate.deadline = deadline
        gate.isolated_tick = (isolated and board is not None and line is None and bool(clocks.control & 2))
        gate.isolated_board = (deadline == board and deadline < budget and line is None
                               and deadline != timer)

    def write_systick(_cpu, _access, address, size, value, _data):
        if size != 4:
            return
        current = gate.executed if gate is not None else executed
        clocks.write(address - 0xe000e010, value, current)
        if gate is not None:
            update_deadline()

    def read_systick(core, _access, address, size, _value, _data):
        if size == 4:
            current = gate.executed if gate is not None else executed
            value = clocks.read(address - 0xe000e010, current)
            if value is not None:
                core.mem_write(address, struct.pack("<I", value))

    interrupt_priority = bytearray(16 + 64)

    def write_priority(_cpu, _access, address, size, value, _data):
        store_priority(interrupt_priority, address, size, value)
        if gate is not None:
            gate.pend_priority = interrupt_priority[14]
            gate.tick_priority = interrupt_priority[15]
        request_instruction_check()

    def interrupts_unmasked(priority):
        if (read_cpu_word(REG_XPSR) & 0x1ff
                or read_cpu_word(REG_PRIMASK)
                or read_cpu_word(REG_FAULTMASK)):
            return False
        basepri = read_cpu_word(REG_BASEPRI)
        return not basepri or priority < basepri

    interrupt_mask_reader = interrupts_unmasked

    def advance_board(board_ticks):
        nonlocal powered_off
        if window is not None:
            if active_clock is not None:
                window.service_controls(save_session, rtc)
                window.apply_clock_gap(rtc, clocks.board_ticks)
            else:
                window.service_controls(save_session)
            if save_store is not None and getattr(window, "reset_requested", False):
                powered_off = True
                cpu.emu_stop()
                return False
        rtc_ticks = board_ticks if window is None else window.pace(clocks.board_ticks)
        if getattr(window, "care_pending", 0) and not window.replay_remaining:
            window.care_flush(external, party)
        if (getattr(window, "device_sync", False) and board and save_store is not None
                and save_store.loaded and clocks.board_ticks >= window.next_clock_check):
            window.align_clock(rtc, clocks.board_ticks)
        if getattr(window, "timing_enabled", False):
            window.timing_sample(clocks.board_ticks, executed, systick_speed, cpu_hz, systick_count)
        if board:
            return rtc_ticks or 0
        if rtc_ticks:
            rtc.tick(rtc_ticks)
        if audio is not None:
            if board_ticks == 1:
                audio.tick()
            else:
                for _ in range(board_ticks):
                    audio.tick()
        return True

    def service_board():
        nonlocal executed
        if (saves.pending_program or jpeg_encoder.input_completion or jpeg_encoder.output_check
                or jpeg_decoder.input_completion or jpeg_decoder.output_check):
            count_instruction(cpu, 0, 0, None)
            return
        executed = gate.executed
        if window is not None and window.closed.is_set():
            cpu.emu_stop()
            return
        if saves.mirror_sectors:
            saves.sync_save_alias()
        if advance_board(clocks.board_elapsed(executed)):
            update_deadline()
            executed += 1
            gate.executed = executed

    def count_instruction(core, _address, _size, _data):
        nonlocal executed, next_vector, systick_pending, pendsv_pending, powered_off
        if native_pending:
            status = gate.pending_status
            systick_pending = bool(status & (1 << 26))
            pendsv_pending = bool(status & (1 << 28))
        if gate is not None:
            executed = gate.executed
            if executed >= budget:
                core.emu_stop()
                return
        if saves.pending_program:
            saves.finish_program()
        if jpeg_encoder.input_completion or jpeg_encoder.output_check:
            jpeg_encoder.finish_dma(core)
        if jpeg_decoder.input_completion or jpeg_decoder.output_check:
            jpeg_decoder.finish_dma(core)
        if window is not None and window.closed.is_set():
            core.emu_stop()
            return
        if gate is None or executed >= gate.deadline:
            if saves.mirror_sectors:
                saves.sync_save_alias()
            if camera.line_deadline is not None:
                camera.service_line(executed)
            if clocks.timer_deadline is not None and executed >= clocks.timer_deadline:
                systick_pending |= clocks.timer_elapsed(executed)
            if native_icsr and systick_pending:
                gate.pending_status |= 1 << 26
            board_ticks = clocks.board_elapsed(executed)
            if board_ticks and not advance_board(board_ticks):
                return
            if gate is not None:
                update_deadline()
        # A plain board edge usually has no interrupt sources. Check the
        # raw latches before constructing masks or evaluating priorities.
        if (gate is not None and not (systick_pending or pendsv_pending
                or graphics.refresh_pending or graphics.hblank_pending or adc.pending
                or camera.pending or camera.line_pending or camera.scaler_pending
                or software_pending or jpeg_encoder.pending_irq or jpeg_decoder.pending_irq)):
            gate.force = 0
            executed += 1
            gate.executed = executed
            return
        display_pending = enabled_irqs & (1 << DISPLAY_IRQ) and graphics.irq_pending()
        hblank_pending = enabled_irqs & (1 << HBLANK_IRQ) and graphics.hblank_irq_pending()
        adc_pending = adc.pending and enabled_irqs & (1 << ADC_IRQ)
        camera_pending = camera.pending and enabled_irqs & (1 << CAMERA_FRAME_IRQ)
        line_pending = camera.line_pending and enabled_irqs & (1 << CAMERA_LINE_IRQ)
        scaler_pending = camera.scaler_pending and enabled_irqs & (
            (1 << SCALER_INPUT_IRQ) | (1 << SCALER_OUTPUT_IRQ)
        )
        jpeg_pending = ((software_pending | jpeg_encoder.pending_irq | jpeg_decoder.pending_irq)
                        & enabled_irqs & JPEG_IRQ_MASK)
        peripheral_pending = (display_pending or hblank_pending or adc_pending or camera_pending
                              or line_pending or scaler_pending or jpeg_pending)
        interrupt_pending = pendsv_pending or systick_pending or peripheral_pending
        if gate is not None:
            gate.force = bool(interrupt_pending)
        if interrupt_pending and (gate is None or not gate.exception_active):
            if not peripheral_pending:
                if pendsv_pending and (not systick_pending or interrupt_priority[14] <= interrupt_priority[15]):
                    vector = 14
                else:
                    vector = 15
                priority = interrupt_priority[vector]
                if native_pending and native_run and not (pendsv_pending and systick_pending):
                    gate.sole_irq = vector
            else:
                candidates = []
                if pendsv_pending:
                    candidates.append((interrupt_priority[14], 14))
                if systick_pending:
                    candidates.append((interrupt_priority[15], 15))
                if display_pending:
                    candidates.append((interrupt_priority[DISPLAY_VECTOR], DISPLAY_VECTOR))
                if hblank_pending:
                    candidates.append((interrupt_priority[HBLANK_VECTOR], HBLANK_VECTOR))
                if adc_pending:
                    candidates.append((interrupt_priority[ADC_VECTOR], ADC_VECTOR))
                if camera_pending:
                    priority = interrupt_priority[CAMERA_FRAME_VECTOR]
                    candidates.append((priority, CAMERA_FRAME_VECTOR))
                if line_pending:
                    priority = interrupt_priority[CAMERA_LINE_VECTOR]
                    candidates.append((priority, CAMERA_LINE_VECTOR))
                if scaler_pending:
                    for irq in camera.scaler_pending:
                        if enabled_irqs & (1 << irq):
                            candidates.append((interrupt_priority[16 + irq], 16 + irq))
                if jpeg_pending:
                    for irq in JPEG_IRQS:
                        if jpeg_pending & (1 << irq):
                            candidates.append((interrupt_priority[16 + irq], 16 + irq))
                priority, vector = min(candidates)
            if gate is not None:
                gate.highest_priority = priority
            if native_run:
                gate.run_api.vector = vector
                return
            if interrupt_mask_reader(priority):
                next_vector = vector
                core.emu_stop()
                return
        executed += 1
        if gate is not None:
            gate.executed = executed

    def request_instruction_check(*_args):
        # Always service the next instruction after MMIO, even inside an ISR.
        if gate is not None:
            gate.force = 2

    def record_fault(_cpu, access, address, size, value, _data):
        nonlocal fault
        fault = f"memory access {access} at 0x{address:08x}, size {size}, value 0x{value:x}"
        return False

    def trace_access(core, access, address, size, value, _data):
        pc = read_cpu_word(REG_PC)
        operation = "read" if access == MEM_READ else f"write 0x{value:x}"
        event = f"PC 0x{pc:08x}  {address:#010x}  {size} bytes  {operation}"
        if not accesses or accesses[-1] != event:
            accesses.append(event)

    brightness_filter = gate.brightness_filter() if gate is not None else None
    if gate is not None:
        gate.on_service = count_instruction
        gate.install_board_service(cpu, service_board)
    native_inputs = map_gpio(cpu, touch, gate, board_status)
    if window is not None and hasattr(window, "bind_pads"):
        window.bind_pads(gate.pad_writer() if native_inputs else None)
    if not native_inputs:
        cpu.hook_add(HOOK_MEM_READ, read_shutter, begin=SHUTTER_STATUS, end=SHUTTER_STATUS + 3)
    convert_scanout = frame_rgb888 if gate is None else gate.rgb_converter(PANEL_WIDTH * PANEL_HEIGHT, frame_rgb888)
    read_cpu_word = cpu.reg_read if gate is None else gate.word_reader(cpu)
    if gate is not None and board is None:
        camera.convert_yuyv = gate.camera_converter()
        camera.scale_yuyv = gate.camera_scaler()
        interrupt_mask_reader = gate.interrupt_mask_reader(cpu) or interrupts_unmasked
    if board is None:
        if (trace_mmio or gate is None or
                not gate.install_lcd_control_write(cpu, HOOK_MEM_WRITE, LCD_CONTROL, LCD_DATA, lcd.transfer)):
            cpu.hook_add(HOOK_MEM_WRITE, lcd_transfer, begin=LCD_CONTROL, end=LCD_CONTROL + 3)
        if gate is None or not gate.install_lcd_control_read(cpu, HOOK_MEM_READ, LCD_CONTROL):
            cpu.hook_add(HOOK_MEM_READ, read_command_control, begin=LCD_CONTROL, end=LCD_CONTROL + 3)
    if gate is not None:
        saves.request_check = request_instruction_check
    if gate is None:
        cpu.hook_add(HOOK_CODE, count_instruction)
    else:
        if board is None:
            update_deadline()
        handlers = gate.exception_handlers(frame_registers)
        if handlers is not None:
            enter_exception, return_exception = handlers
        # These writes can make work pending before the next timer deadline.
        if board is None:
            for register in (ADC_CONTROL, DISPLAY_INTERRUPT_ENABLE, NVIC_SET_PENDING, NVIC_SET_PENDING + 4,
                             NVIC_ENABLE, NVIC_ENABLE + 4):
                cpu.hook_add(HOOK_MEM_WRITE, request_instruction_check,
                             begin=register, end=register + 3)
        for jpeg in jpeg_devices:
            for register in (jpeg.base, jpeg.input_control, jpeg.output_control):
                cpu.hook_add(HOOK_MEM_WRITE, request_instruction_check,
                             begin=register, end=register + 3)
    suspension = None
    powered_off = False
    if known_firmware:
        if board:
            board.bind_assets(flash, party)
        elif not party:
            install_food_bank(cpu, flash, HOOK_CODE, REG_R1)
        combined = board is not None and hasattr(board.lib, "pix_combined_hooks")
        callbacks = {}
        if window is not None and hasattr(window, "standby"):
            def idle_timeout(core, _address, _size, _data):
                # Keep the CPU and RAM alive across display sleep. A normal
                # Qt exit can then suspend this board even while asleep.
                if getattr(window, "alarm_lab", False):
                    return
                if (board and save_store and active_clock is not None
                        and (getattr(window, "alarm_wake", False) or
                             (getattr(window, "device_sync", False) and window.replay_remaining))
                        and not window.keep_lcd):
                    return
                if save_store is None or (board and active_clock is not None):
                    window.standby(rtc, save_session)
                    window.present(window.pixels)
                    core.reg_write(REG_PC, 0x621)
                    return
                if window.keep_lcd:
                    core.reg_write(REG_PC, 0x621)

            def power_latch(core, _address, _size, _data):
                nonlocal powered_off
                # The verified shutdown routine has finished programming NOR
                # and asserted P4.10. Ignore ordinary pin writes during startup.
                if core.mem_read(0x4001c001, 1)[0] & 4:
                    window.arm_wake()
                    powered_off = True
                    core.emu_stop()

            callbacks[0x610] = idle_timeout
            if hasattr(window, "care_dispatch"):
                def care_call(core, address, size, data):
                    window.care_dispatch(external, party)
                callbacks[0x10003be0 if party else 0x100036c6] = care_call
            if save_store is not None:
                latch = 0x10044a42 if party else 0x1003bf78
                callbacks[latch] = power_latch
            if not combined:
                for address, callback in callbacks.items():
                    cpu.hook_add(HOOK_CODE, callback, begin=address, end=address)
        if window is not None:
            # Let the guest run its checksum, copy and panel wait routines.
            fast_paths = {0x10047bd2 if party else 0x1003f09a: board.snapshot if board else read_panel_snapshot}
            if gate is not None and party:
                gate.party_idle = 1
            # Keep the Wave 2 copy and panel paths disabled on Party.
            if combined:
                gate.install_fast_paths(cpu, {**callbacks, **fast_paths})
            elif gate is not None and not party:
                gate.install_fast_paths(cpu, fast_paths)
            else:
                for address, callback in fast_paths.items():
                    cpu.hook_add(HOOK_CODE, callback, begin=address, end=address)
    if board is None:
        cpu.hook_add(HOOK_MEM_WRITE, write_priority, begin=SYSTEM_PRIORITY, end=SYSTEM_PRIORITY + 11)
        cpu.hook_add(HOOK_MEM_WRITE, write_priority, begin=NVIC_PRIORITY, end=NVIC_PRIORITY + 63)
    if gate is None or not gate.install_interrupt(cpu, HOOK_INTR, handle_exception):
        cpu.hook_add(HOOK_INTR, handle_exception)
    cpu.hook_add(HOOK_MEM_INVALID, record_fault)
    if gate is not None:
        gate.native_returns = sum(1 << v for v in {
            11, ADC_VECTOR, HBLANK_VECTOR, CAMERA_FRAME_VECTOR, CAMERA_LINE_VECTOR,
            *SCALER_VECTORS, *JPEG_VECTORS} if v < 64)
    if board is None:
        for register in NVIC_BANKS:
            cpu.hook_add(HOOK_MEM_WRITE, write_nvic, begin=register, end=register + 7)
            cpu.hook_add(HOOK_MEM_READ, read_nvic, begin=register, end=register + 7)
    native_icsr = gate is not None and gate.install_icsr_read(cpu, HOOK_MEM_READ)
    native_pending = native_icsr and gate.install_icsr_read(cpu, HOOK_MEM_WRITE, write=True)
    if not native_pending:
        cpu.hook_add(HOOK_MEM_WRITE, write_icsr, begin=0xe000ed04, end=0xe000ed07)
        if gate is not None:
            cpu.hook_add(HOOK_MEM_WRITE, request_instruction_check, begin=0xe000ed04, end=0xe000ed07)
    if not native_icsr:
        cpu.hook_add(HOOK_MEM_READ, read_icsr, begin=0xe000ed04, end=0xe000ed07)
    if board is None:
        cpu.hook_add(HOOK_MEM_WRITE, write_systick, begin=0xe000e010, end=0xe000e01b)
        cpu.hook_add(HOOK_MEM_READ, read_systick, begin=0xe000e010, end=0xe000e01b)
    if trace_mmio:
        cpu.hook_add(HOOK_MEM_READ | HOOK_MEM_WRITE, trace_access,
                     begin=0x40000000, end=0x5fffffff)
    try:
        native_run = gate.runner(cpu, native_pending) if gate is not None else None
        entry = reset
        if board:
            def event(kind, arg, data, length):
                nonlocal systick_count, executed, saved_clock_revision
                if kind == 0:
                    window.clear_frame()
                elif kind == 1:
                    window.publish_ppu_frame(ctypes.string_at(data, length))
                elif kind == 2:
                    return window.frame_due()
                elif kind == 3:
                    if audio_sink:
                        audio_sink(ctypes.string_at(data, length))
                elif kind == 4:
                    if window.closed.is_set():
                        return -1
                    executed = gate.executed
                    if saves.mirror_sectors:
                        saves.sync_save_alias()
                    delta = arg - clocks.board_ticks
                    clocks.board_ticks = arg
                    elapsed = advance_board(delta)
                    return -1 if elapsed is False else elapsed
                elif kind == 5:
                    systick_count = arg
                    touch.tick(arg, window.sample_inputs(clocks.board_ticks))
                    if save_store is not None and arg % 250 == 0:
                        persist_save()
                        if not rtc.transfer_active and rtc.settings_revision != saved_clock_revision:
                            persist_clock()
                            saved_clock_revision = rtc.settings_revision
                    return touch.active
                else:
                    return images.event(kind, arg, data, length)
            suspension = None
            if save_store is not None and active_clock is not None and hasattr(board.lib, 'pix_suspend'):
                from native_board import Suspension
                suspension = Suspension(board, save_store)
                entry = suspension.restore(window, clocks) or reset
            board.run(entry, event)
            executed = gate.executed
        while not board and executed < budget:
            next_vector = None
            # The native gate already stops at the instruction budget.
            count = budget - executed if gate is None else 0
            try:
                if native_run:
                    resume_pc = native_run(entry)
                    next_vector = gate.run_api.vector or None
                else:
                    cpu.emu_start(entry, 0xffffffff, count=count)
            except OSError as error:
                # A Windows native access violation can leave the engine unusable.
                # Keep the committed flash and RTC files and let the host recover.
                message = (f"Pix native CPU failure at entry 0x{entry:08x}, "
                           f"after {executed} instructions and {systick_count} SysTicks: {error}")
                print(message, file=sys.stderr)
                if save_store is not None:
                    try:
                        save_store.save_fault(message + "\n")
                    except OSError as report_error:
                        print(f"Unable to save Pix fault report: {report_error}", file=sys.stderr)
                return 3
            if gate is not None:
                executed = gate.executed
            if next_vector is None:
                break
            if not (resume_pc if native_run else enter_exception(cpu, next_vector)):
                fault = f"invalid exception vector {next_vector}"
                break
            if gate is not None:
                gate.exception_active = next_vector
            if next_vector == 14:
                pendsv_pending = False
                if native_icsr:
                    gate.pending_status &= ~(1 << 28)
                pendsv_count += 1
            elif next_vector == DISPLAY_VECTOR:
                graphics.interrupts += 1
            elif next_vector == HBLANK_VECTOR:
                pass  # The guest clears the slice interrupt through the display status register.
            elif next_vector == ADC_VECTOR:
                adc.pending = False
                adc_interrupts += 1
            elif next_vector == CAMERA_FRAME_VECTOR:
                camera.pending = False
                camera.interrupts += 1
            elif next_vector == CAMERA_LINE_VECTOR:
                camera.line_complete()
                if camera.row:
                    camera.line_deadline = executed + camera_line_steps
                if gate is not None:
                    update_deadline()
                    gate.force = 2
            elif next_vector in SCALER_VECTORS:
                camera.scaler_pending.discard(next_vector - 16)
            elif next_vector in JPEG_VECTORS:
                irq = 1 << (next_vector - 16)
                software_pending &= ~irq
                jpeg_encoder.pending_irq &= ~irq
                jpeg_decoder.pending_irq &= ~irq
                jpeg_interrupts += 1
            else:
                direct_tick = native_run and gate.tick_taken
                if direct_tick:
                    gate.tick_taken = 0
                    clocks.timer_elapsed(executed)
                    if saves.mirror_sectors:
                        saves.sync_save_alias()
                systick_pending = False
                if native_icsr:
                    gate.pending_status &= ~(1 << 26)
                systick_count += 1
                touch.tick(systick_count, window.sample_inputs(clocks.board_ticks) if window is not None else 0)
                if native_inputs:
                    gate.buttons = touch.active
                # Sample the display clock here, but do not stretch its period
                # when multiple SysTick edges coalesce into one pending IRQ.
                graphics.tick(clocks.board_ticks)
                if graphics.in_blank:
                    complete_ppu_transfer()
                if text3.tick(clocks.board_ticks):
                    graphics.hblank_pending = True
                elif not text3.enabled:
                    graphics.hblank_pending = False
                previous_line = camera.line_deadline
                camera.tick(clocks.board_ticks)
                if camera.capture_state_changed:
                    camera.capture_state_changed = False
                    if window is not None:
                        window.set_camera_active(camera.capturing)
                if gate is not None and (direct_tick or camera.line_deadline != previous_line):
                    update_deadline()
                if gate is not None and (graphics.refresh_pending or graphics.hblank_pending or camera.pending
                                         or camera.line_pending or camera.scaler_pending):
                    gate.force = 2
                if save_store is not None and systick_count % 250 == 0:
                    persist_save()
                    if not rtc.transfer_active and rtc.settings_revision != saved_clock_revision:
                        persist_clock()
                        saved_clock_revision = rtc.settings_revision
                if window is not None:
                    panel_due = lcd.scan_due(clocks.board_ticks)
                    if lcd.sleeping or not lcd.display_on or graphics.ppu_enabled:
                        direct_pixels_shown = None
                        if lcd.sleeping or not lcd.display_on:
                            window.clear_frame()
                    elif ((lcd.initialized or last_ppu_rgb is not None)
                          and direct_pixels_shown != lcd.pixels_written and window.frame_due()):
                        frame = lcd.frame()
                        if frame is None:
                            lcd.pending_scanout = None
                            window.clear_frame()
                        else:
                            lcd.pending_scanout = frame
                        direct_pixels_shown = lcd.pixels_written
                    if panel_due:
                        scan_panel()
            entry = resume_pc if native_run else read_cpu_word(REG_PC) | 1
        reason = "instruction limit" if executed >= budget else "CPU stopped"
    except CpuError as error:
        reason = str(error)
        if gate is not None:
            executed = gate.executed
    if gate is not None and hasattr(gate, "profile"):
        import json
        print("PIX_CPU_PROFILE " + json.dumps(gate.profile_report()), file=sys.stderr)
    if audio is not None:
        audio.flush()
    pc = cpu.reg_read(REG_PC)
    closed = window is not None and window.closed.is_set()
    if save_store is not None and (fault or (not closed and not powered_off and reason != "instruction limit")):
        report = [
            f"Firmware SHA-1: {hashlib.sha1(flash).hexdigest()}",
            f"Stopped after {executed} instructions at PC 0x{pc:08x}",
            f"SysTick exceptions dispatched: {systick_count}",
            f"Display interrupts dispatched: {graphics.interrupts if not board else board.lib.pix_display_count(board.state)}",
            reason,
        ]
        if fault:
            report.append(fault)
        try:
            save_store.save_fault("\n".join(report) + "\n")
            print(f"Pix fault report: {save_store.fault_path}")
            if window is not None:
                window.fault_saved = True
        except OSError as error:
            print(f"Unable to save Pix fault report: {error}", file=sys.stderr)
    if not board:
        saves.finish_program()
        saves.sync_save_alias()
    persist_save()
    if window is not None:
        rtc_ticks = window.take_clock_ticks()
        if rtc_ticks:
            rtc.tick(rtc_ticks)
    if rtc.transfer_active:
        rtc.end_transfer()
    persist_clock()
    if save_store is not None:
        save_store.flush()
    if closed:
        if board and suspension and not powered_off and not fault and not window.reset_requested:
            try:
                suspension.save()
            except OSError as error:
                print(f"Pix suspension unavailable: {error}")
        return 0
    if powered_off and not fault:
        print(f"Pix power off: {saves.erases} erases, {saves.writes} writes", flush=True)
        window.power_clock = rtc
        return POWER_OFF
    if board:
        print(reason, fault or "")
        return int(bool(fault) or executed < budget)
    print(f"Stopped after {executed} instructions at PC 0x{pc:08x}")
    print(f"Supervisor calls dispatched: {svc_count}")
    if native_run:
        pendsv_count += gate.run_api.pendsv_count
    print(f"PendSV exceptions dispatched: {pendsv_count}")
    print(f"SysTick exceptions dispatched: {systick_count}")
    print(f"Graphics DMA fills completed: {graphics.fills}")
    if graphics.copies:
        print(f"Graphics DMA copies completed: {graphics.copies}")
    print(f"Display interrupts dispatched: {graphics.interrupts}")
    print(f"Battery ADC conversions: {adc.conversions}, interrupts dispatched: {adc_interrupts}")
    for jpeg in jpeg_devices:
        if jpeg.tables_loaded:
            print(f"JPEG {jpeg.mode} quantization table uploads: {jpeg.tables_loaded}")
        if jpeg.input_bytes:
            print(f"JPEG {jpeg.mode} DMA input: {jpeg.input_bytes} bytes staged")
        if jpeg.output_bytes:
            print(f"JPEG {jpeg.mode} DMA output: {jpeg.output_bytes} bytes written")
    if jpeg_interrupts:
        print(f"JPEG interrupts dispatched: {jpeg_interrupts}")
    if copy_dma.bytes_copied:
        print(f"General-purpose DMA: {copy_dma.bytes_copied} bytes copied")
    if camera.sensor.id_reads:
        print(f"Camera sensor ID reads: {camera.sensor.id_reads}, frame interrupts: {camera.interrupts}")
        print(f"Camera data: {camera.transferred} bytes captured")
        print(f"Scaler data: {camera.scaled_bytes} bytes written")
    if camera.csc_bytes:
        print(f"Photo color conversion: {camera.csc_bytes} bytes written")
    print(f"RTC seconds advanced: {rtc.seconds_elapsed}, time bytes read: {rtc.time_reads}, "
          f"time bytes written: {rtc.time_writes}")
    print(f"Save flash: {saves.erases} sectors erased, {saves.writes} writes")
    if taps:
        print(f"Active touch levels read by firmware: {gate.touch_reads if native_inputs else touch.active_reads}")
    print(f"LCD pixels received: {lcd.pixels_written}")
    snapshot_saved = True
    if snapshot is not None:
        snapshot_saved = lcd.save_png(snapshot)
        if snapshot_saved:
            print(f"Saved LCD snapshot to {snapshot}")
        else:
            print("LCD snapshot unavailable: no visible pixels received")
    if sprite_preview is not None:
        frame = scanout.render(text3.frame, known_firmware and lcd.bgr)
        if frame is None:
            snapshot_saved = False
            print("PPU preview unavailable: display processor disabled")
        else:
            frame = apply_brightness(cpu, frame)
            save_rgb_png(sprite_preview, frame_rgb888(frame, lcd.bgr))
            print(f"Saved PPU preview to {sprite_preview}")
    if accesses:
        print("Recent peripheral accesses")
        print(*accesses, sep="\n")
    if lcd_commands:
        print("Recent LCD commands and data")
        for command, data in lcd_commands:
            print(f"{command:02x}", *(f"{value:02x}" for value in data))
    if fault:
        print(fault)
    print(reason)
    return 0 if reason == "instruction limit" and fault is None and snapshot_saved else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="tamapix.zip or raw 25q64.u5")
    parser.add_argument("--inspect", action="store_true", help="inspect without executing the CPU")
    parser.add_argument("--instructions", type=int,
                        help="instruction budget (default: 3000000 in headless mode)")
    parser.add_argument("--trace-mmio", action="store_true", help="show recent peripheral accesses")
    parser.add_argument("--lcd-snapshot", type=Path, help="save a PNG if the LCD receives pixels")
    parser.add_argument("--audio-wav", type=Path, help="record the emulated chime timer to WAV")
    parser.add_argument("--camera-image", type=Path, help="use a JPEG as the camera source")
    parser.add_argument("--original-camera-delay", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--mute", action="store_true", help="disable sound in the preview window")
    parser.add_argument("--sprite-preview", type=Path,
                        help="save a PNG of the composited PPU frame")
    parser.add_argument("--window", action="store_true", help="show the interactive Pix display")
    parser.add_argument("--qt-session", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--active-clock", nargs=2, type=int, help=argparse.SUPPRESS)
    parser.add_argument("--sync-device-clock", action="store_true")
    parser.add_argument("--systick-speed", type=int,
                        help="diagnostic CPU-cycle multiplier per executed instruction")
    parser.add_argument("--cpu-hz", type=int, help="nominal emulated CPU clock")
    parser.add_argument("--timer-hz", type=int, help="SysTick clock before its divider")
    parser.add_argument("--tap", action="append", type=parse_tap, default=[],
                        metavar="BUTTON@TICK:DURATION", help="schedule A, B, C or the shutter (S)")
    parser.add_argument("--rtc-start", type=datetime.fromisoformat,
                        metavar="YYYY-MM-DDTHH:MM:SS", help="initial date and time of the RTC")
    parser.add_argument("--save-flash", type=Path, help="restore and persist game data separately")
    parser.add_argument("--board-status", type=lambda value: int(value, 0),
                        help="initial value of experimental register 0x45000300")
    args = parser.parse_args(argv)
    if args.active_clock is not None and (not args.qt_session or min(args.active_clock) < 0):
        parser.error("--active-clock requires a Qt session and nonnegative values")
    if args.qt_session:
        args.window = True
        # Keep the binary output pipe separate from firmware diagnostics.
        qt_output = sys.stdout.buffer
        sys.stdout = sys.stderr
    if args.instructions is None:
        args.instructions = (1 << 63) - 1 if args.qt_session else (
            2_000_000_000 if args.window else 3_000_000
        )
    # Both Pix revisions initialize SystemCoreClock to 96 MHz and load
    # SysTick with 95999. Keep the estimated host instruction budget near
    # 5.4M guest instructions/s without overclocking the firmware timer.
    nominal = DEFAULT_CLOCK_HZ
    if args.cpu_hz is None:
        args.cpu_hz = nominal
    if args.timer_hz is None:
        args.timer_hz = nominal
    if args.systick_speed is None:
        args.systick_speed = 18 if args.window else 1
    if args.board_status is None:
        args.board_status = 0x8000 if args.window else 0
    if args.instructions < 1:
        parser.error("--instructions must be positive")
    if args.systick_speed < 1:
        parser.error("--systick-speed must be positive")
    if args.cpu_hz < 1 or args.timer_hz < 1:
        parser.error("--cpu-hz and --timer-hz must be positive")
    if args.rtc_start is not None and (
        not 2000 <= args.rtc_start.year <= 2099 or args.rtc_start.tzinfo is not None
    ):
        parser.error("--rtc-start must be a local date and time between 2000 and 2099")
    if not 0 <= args.board_status <= 0xffffffff:
        parser.error("--board-status must be a 32-bit unsigned integer")

    try:
        flash = read_flash(args.firmware)
        image, xip_offset, sp, reset = boot_image(flash)
        digest = hashlib.sha1(flash).hexdigest()
        identity = REVISIONS.get(digest, "unverified revision")
        print(f"SHA-1 {digest} ({identity})")
        print(f"Sonix SNC7320A   SP 0x{sp:08x}   reset vector 0x{reset:08x}")
        if args.inspect:
            return 0

        camera_source = image_source(args.camera_image) if args.camera_image is not None else test_pattern

        def run(save_store=None, window=None, audio_sink=None):
            return run_boot(flash, image, xip_offset, sp, reset, args.instructions,
                            args.trace_mmio, args.board_status, args.lcd_snapshot,
                            args.sprite_preview, args.systick_speed, args.tap, args.rtc_start,
                            save_store, window, audio_sink=audio_sink,
                            camera_source=window.camera_source if args.qt_session else camera_source,
                            cpu_hz=args.cpu_hz, timer_hz=args.timer_hz,
                            active_clock=args.active_clock)

        def launch(save_store=None):
            def execute(audio_sink=None):
                if args.window:
                    from viewer import run_window

                    def interactive(window):
                        if args.mute or sys.platform != "win32":
                            return run(save_store, window, audio_sink)
                        from windows_audio import WaveOut
                        try:
                            playback = WaveOut()
                        except OSError as error:
                            print(f"Pix audio unavailable: {error}", file=sys.stderr)
                            return run(save_store, window, audio_sink)

                        def output(data):
                            playback.write(data)
                            if audio_sink is not None:
                                audio_sink(data)

                        try:
                            return run(save_store, window, output)
                        finally:
                            playback.close()

                    if args.qt_session:
                        from qt_session import run_qt

                        def qt_interactive(window):
                            window.device_sync = args.sync_device_clock
                            if save_store is not None:
                                save_store.enable_background_writes()

                            def save_standby_clock():
                                pending = min(2592000000, window.deferred_ticks + window.replay_remaining + window.resume_ticks)
                                save_store.save_clock(clock, pending if args.active_clock is not None else None)
                                save_store.flush()

                            def output(data):
                                window.audio(data)
                                if audio_sink is not None:
                                    audio_sink(data)
                            while True:
                                result = run(save_store, window, audio_sink if args.mute else output)
                                if result is not POWER_OFF:
                                    return result
                                # Drop the old CPU, RAM and native callbacks before
                                # waiting for the next power-on edge.
                                gc.collect()
                                clock = window.power_clock
                                window.set_camera_active(False)
                                if window.reset_requested:
                                    window.clear_frame()
                                else:
                                    window.standby(clock, save_standby_clock)
                                if window.closed.is_set():
                                    return 0
                                save_standby_clock()
                                # The next boot takes pending time from the clock file once.
                                window.resume_ticks = window.replay_remaining = 0
                                window.report_replay()
                                save_store.load()
                                window.reset_board()

                        return run_qt(qt_interactive, qt_output)
                    return run_window(interactive)
                return run(save_store, audio_sink=audio_sink)

            if args.audio_wav is None:
                return execute()
            import wave
            with args.audio_wav.open("xb") as file, wave.open(file, "wb") as recording:
                recording.setparams((1, 2, SAMPLE_RATE, 0, "NONE", "not compressed"))
                return execute(recording.writeframesraw)

        if args.save_flash is None:
            return launch()
        save_path = args.save_flash.resolve()
        rtc_path = save_path.with_name(save_path.name + ".rtc")
        fault_path = save_path.with_name(save_path.name + ".fault.txt")
        flash_path = save_path.with_name(save_path.name + ".flash")
        input_paths = (args.firmware, args.camera_image)
        if any(path.resolve() == source.resolve() or (
                path.exists() and path.samefile(source))
               for path in (save_path, rtc_path, fault_path, flash_path)
               for source in input_paths if source is not None):
            raise ValueError("save files must use different paths from the firmware and camera image")
        save_path.parent.mkdir(parents=True, exist_ok=True)
        with SaveStore(save_path, flash, party=digest == PARTY_SHA1) as save_store:
            if args.qt_session:
                save_store.initialize_pet()
            return launch(save_store)
    except (OSError, ValueError, RuntimeError, zipfile.BadZipFile) as error:
        print(error, file=sys.stderr)
    except ImportError as error:
        print(f"Pix module could not be loaded ({error})", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())

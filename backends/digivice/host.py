"""Headless BrickEmuPy adapter for TamaEmu's LCD and PCM protocol."""
import json
import math
from pathlib import Path
import struct
import sys
import time
import zlib

from brickcore.GPL191X import GPL191X


MODELS = {
    "dpower": (2200000, (("EF", 1), ("EF", 4), ("EF", 2), ("EF", 16),
                          ("CD", 4), ("CD", 2))),
    "dtector": (2400000, (("EF", 1), ("EF", 2), ("EF", 4), ("EF", 16),
                           ("CD", 1), ("CD", 2))),
}
PITCH = 10
DOT = 8
MARGIN = 4


class Hardware:
    def __init__(self, model, clock, rate):
        self.model = model
        self.clock = clock
        self.rate = rate
        self.cycles = 0
        self.port_ef = 0
        self.wave = False
        self.sample = 0
        self.edges = []
        self.targets = [(0, 0)] * 2
        self.previous_targets = self.targets.copy()
        self.phases = [0.0, 0.0]
        self.frequencies = [0, 0]
        self.levels = [0.0, 0.0]
        self.smoothing = 1 - math.exp(-1 / (rate * 0.0015))

    def register_pin_device(self, device):
        self.cpu = device

    def emit_port(self, device, port, value):
        if self.model == "dtector" and port == "EF" and (self.port_ef ^ value) & 32:
            self.port_ef = value
            self.update_wave()

    def update_wave(self):
        self.cpu.pin_handler("CD", 2, int(bool(self.port_ef & 32)) if self.wave else -1)

    def emit_audio(self, channel, value):
        frequency, _, level, _ = value or (0, False, 0, 0)
        if frequency >= self.rate / 2:
            frequency, level = 0, 0
        target = (frequency, level)
        if target != self.previous_targets[channel]:
            self.previous_targets[channel] = target
            self.edges.append((int(self.cycles * self.rate / self.clock), channel, target))

    def pcm(self, end):
        edges = iter(self.edges)
        event = next(edges, None)
        output = bytearray()
        for sample in range(self.sample, end):
            while event and event[0] <= sample:
                self.targets[event[1]] = event[2]
                event = next(edges, None)
            value = 0
            for channel, (frequency, level) in enumerate(self.targets):
                if level:
                    self.frequencies[channel] = frequency
                self.levels[channel] += (level - self.levels[channel]) * self.smoothing
                frequency = self.frequencies[channel]
                if frequency:
                    self.phases[channel] = (self.phases[channel] + frequency / self.rate) % 1
                phase = self.phases[channel] * math.tau
                value += self.levels[channel] * (math.sin(phase) if frequency else 1)
            output += struct.pack("<h", int(value * 6000))
        self.edges = [] if event is None else [event, *edges]
        self.sample = end
        return output.hex()


def lcd_frame(matrix, ram):
    width = len(matrix[0]) * PITCH + MARGIN * 2
    height = len(matrix) * PITCH + MARGIN * 2
    pixels = bytearray(b"\xff" * (width * height * 4))
    dark = b"\x00\x00\x00\xff" * DOT
    for row, bits in enumerate(matrix):
        for col, bit in enumerate(bits):
            if not ram[bit // 8] & (1 << (bit % 8)):
                continue
            start = ((MARGIN + row * PITCH) * width + MARGIN + col * PITCH) * 4
            for line in range(DOT):
                offset = start + line * width * 4
                pixels[offset:offset + len(dark)] = dark
    return f"DMC IMAGE {width} {height} {zlib.compress(pixels, 1).hex()}"


def run(model, firmware, rate):
    clock, pins = MODELS[model]
    matrix = json.loads(Path(__file__).with_name(model + ".json").read_text(encoding="ascii"))
    hardware = Hardware(model, clock, rate)
    cpu = GPL191X({"rom_path": firmware, "port_pullup": {}}, clock, hardware)
    frame, previous_mask, previous_ram = 0, 0, None
    deadline = time.monotonic()
    while True:
        with open("buttons", "rb") as stream:
            key = stream.read(1)
        if key == b"q":
            return
        mask = key[0] - ord("0") if key else previous_mask
        for index, (port, bit) in enumerate(pins):
            state = 1 << index
            if (mask ^ previous_mask) & state:
                if model == "dtector" and index == 5:
                    hardware.wave = bool(mask & state)
                    hardware.update_wave()
                else:
                    cpu.pin_handler(port, bit, 1 if mask & state else -1)
        previous_mask = mask
        frame += 1
        while hardware.cycles < frame * clock / 60:
            hardware.cycles += cpu.clock()
        ram = cpu.get_VRAM()
        image = lcd_frame(matrix, ram) if ram != previous_ram else "DMC KEEP"
        previous_ram = ram
        print(f"DMC PCM {hardware.pcm(frame * rate // 60)}\n{image}", flush=True)
        deadline += 1 / 60
        now = time.monotonic()
        if deadline > now:
            time.sleep(deadline - now)
        elif now - deadline > 0.1:
            deadline = now


if __name__ == "__main__":
    run(sys.argv[1], sys.argv[2], int(sys.argv[3]))

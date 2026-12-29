# SPDX-License-Identifier: GPL-3.0-or-later
"""Boot-time approximation of the Sonix battery ADC."""

import struct


ADC_BASE = 0x4003a000
ADC_CONTROL = ADC_BASE + 4
ADC_RESULT = ADC_BASE + 8
ADC_IRQ = 9


class BatteryAdc:
    def __init__(self, cpu, write_hook):
        self.pending = False
        self.conversions = 0
        cpu.mem_map(ADC_BASE, 0x1000)
        cpu.hook_add(write_hook, self.write_control, begin=ADC_CONTROL, end=ADC_CONTROL + 3)

    def write_control(self, cpu, _access, _address, size, value, _data):
        if size == 4 and (value & 0x8001) == 0x8001:
            # Fixed 10-bit sample above the firmware's low-battery threshold.
            cpu.mem_write(ADC_RESULT, struct.pack("<I", 800 << 6))
            self.conversions += 1
            self.pending = True

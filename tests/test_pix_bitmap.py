# SPDX-License-Identifier: GPL-3.0-or-later
import unittest
from unittest.mock import Mock

from ppu import TextLayer, TEXT_BITMAP, TEXT_RGB565


class BitmapTest(unittest.TestCase):
    def test_boot_row_address(self):
        cpu = Mock()
        regs = [0] * 64
        regs[4:7] = [TEXT_BITMAP | TEXT_RGB565, 0x40051000, 0x40051400]
        regs[0x24] = 0x30
        layer = TextLayer(cpu, regs, 0)
        cpu.mem_read.side_effect = lambda addr, size: (
            b'\x80\x00' * (size // 2) if addr == layer.numbers else b'\x10' * size)
        layer.draw_bitmap = Mock()
        layer.draw(None)
        self.assertEqual(layer.draw_bitmap.call_args_list[0][0][2], 0x30100080)


if __name__ == '__main__':
    unittest.main()

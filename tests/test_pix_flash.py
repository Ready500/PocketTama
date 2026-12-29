# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with the Pix runtime or PYTHONPATH pointing at backends/tamagotchi-pix."""
import struct
import tempfile
import unittest
from pathlib import Path

from pix_cpu import PROT_ALL, HOOK_MEM_READ, HOOK_MEM_WRITE
from boot_probe import create_cpu
from spi_flash import SaveFlash, SECTOR_SIZE, SPI_CONTROL, SPI_ERASE_SECTOR
from save_store import CHECKSUM_OFFSET, SaveStore, save_crc


class PowerCycleTest(unittest.TestCase):
    def test_party_progress_spans_two_sectors_per_copy(self):
        def copy(value):
            data = bytearray([value]) * (2 * SECTOR_SIZE)
            crc = save_crc(data[:0x100c])
            struct.pack_into("<HH", data, 0x100c, crc, crc ^ 0xffff)
            return bytes(data)

        firmware = b"P" * (4 * SECTOR_SIZE) + copy(1) + copy(2)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "party.tamasave"
            with SaveStore(path, firmware, party=True) as store:
                store.initialize_pet()
                sectors = store.load_flash(0)
                self.assertEqual(len(sectors), 2)
                self.assertEqual(b"".join(sectors.values()) + store.payload,
                                 b"\xff" * (4 * SECTOR_SIZE))
                for i, key in enumerate(sorted(sectors)):
                    sectors[key] = copy(3)[i*SECTOR_SIZE:(i+1)*SECTOR_SIZE]
                store.save_flash(sectors)
                self.assertTrue(store.save(copy(4)))
                sectors[min(sectors)] = bytes(SECTOR_SIZE)
                store.save_flash(sectors)
                self.assertFalse(store.save(bytes(2 * SECTOR_SIZE)))
            with SaveStore(path, firmware, party=True) as store:
                store.initialize_pet()
                self.assertEqual(b"".join(store.load_flash(0).values()), copy(3))
                self.assertEqual(store.payload, copy(4))

    def test_blank_pet_does_not_inherit_dump(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "new.tamasave"
            firmware = b"D" * (4 * SECTOR_SIZE)
            with SaveStore(path, firmware) as store:
                store.initialize_pet()
                self.assertEqual(store.payload, b"\xff" * (2 * SECTOR_SIZE))
                self.assertEqual(firmware[-1:], b"D")

    def test_background_snapshots_are_ordered_and_flushed(self):
        import threading
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "game.tamasave"
            release = threading.Event()
            started = threading.Event()
            written = []

            def delayed(target, data):
                started.set()
                if not release.wait(5):
                    raise TimeoutError
                written.append((target, data))

            with SaveStore(path, bytes(4 * SECTOR_SIZE)) as store:
                store.enable_background_writes()
                with patch.object(store, "write_atomic", side_effect=delayed):
                    try:
                        store.save_flash({0: bytes(SECTOR_SIZE)})
                        self.assertTrue(started.wait(2))
                        store.save_flash({0: bytes([1]) * SECTOR_SIZE})
                        self.assertFalse(written)
                    finally:
                        release.set()
                    store.flush()
                    self.assertEqual([data[-1] for _, data in written], [0, 1])
                with patch.object(store, "write_atomic", side_effect=OSError("disk full")):
                    store.save_flash({})
                    with self.assertRaisesRegex(OSError, "disk full"):
                        store.flush()

    def test_transient_windows_reader_and_permanent_failure(self):
        import os
        from unittest.mock import patch
        replace = os.replace
        error = PermissionError("reader holds file")
        error.winerror = 5
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / "game.tamasave.rtc"
            target.write_bytes(b"old")
            attempts = []

            def busy(src, dst):
                self.assertEqual(target.read_bytes(), b"old")
                attempts.append(src)
                if len(attempts) < 3:
                    raise error
                replace(src, dst)

            with patch("save_store.os.replace", side_effect=busy):
                SaveStore.write_atomic(target, b"new")
            self.assertEqual(len(attempts), 3)
            self.assertEqual(len(set(attempts)), 1)
            with patch("save_store.os.replace", side_effect=error), patch("save_store.time.sleep"):
                with self.assertRaises(PermissionError):
                    SaveStore.write_atomic(target, b"lost")
            self.assertEqual(target.read_bytes(), b"new")
            self.assertEqual(list(target.parent.iterdir()), [target])

    def test_reload_last_complete_sectors(self):
        def sector(byte):
            data = bytearray([byte] * SECTOR_SIZE)
            crc = save_crc(data[:CHECKSUM_OFFSET])
            struct.pack_into("<HH", data, CHECKSUM_OFFSET, crc, crc ^ 0xffff)
            return bytes(data)

        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "game.tamasave"
            firmware = bytes(4 * SECTOR_SIZE)
            with SaveStore(path, firmware) as store:
                self.assertTrue(store.save(sector(1) + sector(2)))
                # The first sector has finished programming. The other
                # sector is still erased at the instant power is lost.
                self.assertTrue(store.save(sector(3) + b"\xff" * SECTOR_SIZE))
                store.load()
                self.assertTrue(store.loaded)
                self.assertEqual(store.payload, sector(3) + sector(2))
            with SaveStore(path, firmware) as reopened:
                reopened.initialize_pet()
                self.assertEqual(reopened.payload, sector(3) + sector(2))


class FlashTests(unittest.TestCase):
    def setUp(self):
        self.cpu = create_cpu()
        self.base = 0x100000
        self.alias = bytearray(b"\xff" * (4 * SECTOR_SIZE))
        self.cpu.mem_map(self.base, len(self.alias))
        self.cpu.mem_write(self.base, bytes(self.alias))
        self.flash = SaveFlash(self.cpu, HOOK_MEM_READ, HOOK_MEM_WRITE, PROT_ALL,
                               self.base, len(self.alias), 0x200000, self.base, self.alias)

    def store(self, offset, data):
        address = self.base + offset
        # The CPU hook runs before the actual guest store.
        self.flash.program(self.cpu, None, address, len(data), int.from_bytes(data, "little"), None)
        self.cpu.mem_write(address, data)
        self.flash.finish_program()
        self.flash.sync_save_alias()
        self.assertEqual(self.cpu.mem_read(self.base, len(self.alias)), self.alias)

    def test_protected_neighbor(self):
        self.flash.open_sector(self.base)
        self.store(SECTOR_SIZE - 1, b"\x12\x34")
        self.assertEqual(self.alias[SECTOR_SIZE - 1:SECTOR_SIZE + 1], b"\x12\xff")
        self.assertEqual(self.flash.dirty, {self.base})

    def test_save_boundary_and_nor_bits(self):
        offset = 2 * SECTOR_SIZE - 1
        self.store(offset, b"\x00\x55")
        self.store(offset, b"\x00\xf0")
        self.assertEqual(self.alias[offset:offset + 2], b"\xff\x50")

    def test_invalid_erase_completes(self):
        self.cpu.mem_write(SPI_CONTROL, struct.pack("<III", SPI_ERASE_SECTOR, 0, 0))
        self.flash.read_control(self.cpu, None, SPI_CONTROL, 4, 0, None)
        self.assertEqual(self.cpu.mem_read(SPI_CONTROL, 4), bytes(4))
        self.assertEqual(self.flash.erases, 0)


if __name__ == "__main__":
    unittest.main()

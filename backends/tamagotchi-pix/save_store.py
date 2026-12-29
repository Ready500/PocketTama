# SPDX-License-Identifier: GPL-3.0-or-later
"""Atomic, firmware-bound storage for the two Pix save sectors."""

import hashlib
import os
import struct
import tempfile
import time

from spi_flash import SAVE_SIZE, SECTOR_SIZE


MAGIC = b"PIXSV\x01\x00\x00"
HASH_SIZE = 32
CHECKSUM_OFFSET = 0xfd8
PARTY_CHECKSUM_OFFSET = 0x100c
RTC_RECORD = struct.Struct("<q9s")
RTC_REPLAY = struct.Struct("<IH")
FLASH_MAGIC = b"PIXFL\x01\x00\x00"
FLASH_RECORD_SIZE = 4 + SECTOR_SIZE


def save_crc_table_entry(byte):
    for _ in range(8):
        byte = (byte >> 1) ^ (0xa001 if byte & 1 else 0)
    return byte


SAVE_CRC_TABLE = tuple(map(save_crc_table_entry, range(256)))


def save_crc(data):
    crc = 0
    for byte in data:
        crc = (crc >> 8) ^ SAVE_CRC_TABLE[(crc ^ byte) & 0xff]
    return crc


def valid_sector(sector, offset=CHECKSUM_OFFSET):
    checksum, complement = struct.unpack_from("<HH", sector, offset)
    if checksum ^ complement != 0xffff:
        return False
    return save_crc(sector[:offset]) == checksum


class SaveStore:
    def __init__(self, path, firmware, party=False):
        self.party = party
        self.party_copy = firmware[-2 * SAVE_SIZE:-SAVE_SIZE] if party else None
        self.path = path
        self.rtc_path = path.with_name(path.name + ".rtc")
        self.flash_path = path.with_name(path.name + ".flash")
        self.fault_path = path.with_name(path.name + ".fault.txt")
        self.identity = MAGIC + hashlib.sha256(firmware[:-SAVE_SIZE]).digest()
        self.payload = firmware[-SAVE_SIZE:]
        self.flash_limit = len(firmware) - SAVE_SIZE
        self.loaded = False
        self._lock = None
        self._writer = None
        self._pending = []

    def __enter__(self):
        lock_path = self.path.with_name(self.path.name + ".lock")
        self._lock = lock_path.open("a+b")
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(self._lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(self._lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            self._lock.close()
            raise RuntimeError(f"Unable to lock Pix save {self.path}: {error}") from error
        try:
            self.load()
        except BaseException:
            self._lock.close()
            raise
        return self

    def __exit__(self, *_exc):
        try:
            self.flush()
        finally:
            if self._writer is not None:
                self._writer.shutdown(wait=True)
                self._writer = None
            self._lock.close()

    def enable_background_writes(self):
        # Only the Qt worker opts in. Keep snapshots ordered under the save
        # lock. The writer never touches the CPU, flash or clock registers.
        from concurrent.futures import ThreadPoolExecutor
        if self._writer is None:
            self._writer = ThreadPoolExecutor(max_workers=1)

    def flush(self):
        while self._pending:
            self._pending.pop(0).result()

    def _commit(self, path, data):
        if self._writer is None:
            self.write_atomic(path, data)
            return
        # Bound retained snapshots even on a stalled disk. Propagate write
        # errors to the worker before accepting additional data.
        while self._pending and (self._pending[0].done() or len(self._pending) >= 4):
            self._pending.pop(0).result()
        self._pending.append(self._writer.submit(self.write_atomic, path, data))

    def load(self):
        offset = len(self.identity)
        size = offset + HASH_SIZE + SAVE_SIZE
        try:
            with self.path.open("rb") as file:
                data = file.read(size + 1)
        except FileNotFoundError:
            return
        if len(data) != size or not data.startswith(self.identity):
            raise ValueError(f"{self.path} is not a Pix save for this firmware")
        payload = data[offset + HASH_SIZE:]
        if hashlib.sha256(payload).digest() != data[offset:offset + HASH_SIZE]:
            raise ValueError(f"{self.path} has an invalid Pix save checksum")
        self.payload = payload
        self.loaded = True

    def initialize_pet(self):
        # A reset leaves NOR intact. Start new pets with erased progress
        # sectors, including the fallback used during partial page writes.
        if not self.loaded:
            self.payload = b"\xff" * SAVE_SIZE
        if self.party:
            self.party_copy = b"\xff" * SAVE_SIZE

    def save(self, payload):
        if len(payload) != SAVE_SIZE:
            raise ValueError("unexpected Pix save payload size")
        # A run can stop between erase and programming. Keep the last complete
        # copy of each sector unless its firmware CRC and complement both pass.
        sectors = []
        stride = SAVE_SIZE if self.party else SECTOR_SIZE
        crc_offset = PARTY_CHECKSUM_OFFSET if self.party else CHECKSUM_OFFSET
        for offset in range(0, SAVE_SIZE, stride):
            end = offset + stride
            sector = payload[offset:end]
            sectors.append(sector if valid_sector(sector, crc_offset) else self.payload[offset:end])
        payload = b"".join(sectors)
        if payload == self.payload:
            return False

        self._commit(self.path, self.identity + hashlib.sha256(payload).digest() + payload)
        self.payload = payload
        return True

    def load_clock(self, clock, active_clock=None):
        size = len(self.identity) + HASH_SIZE + RTC_RECORD.size
        try:
            with self.rtc_path.open("rb") as file:
                data = file.read(size + RTC_REPLAY.size + 1)
        except FileNotFoundError:
            return 0
        record = data[len(self.identity) + HASH_SIZE:]
        expected = self.identity + hashlib.sha256(record).digest() + record
        if len(data) not in (size, size + RTC_REPLAY.size) or data != expected:
            print(f"Ignoring invalid Pix clock data in {self.rtc_path}")
            return 0
        saved_at, registers = RTC_RECORD.unpack_from(record)
        pending, subseconds = RTC_REPLAY.unpack_from(record, RTC_RECORD.size) if len(data) > size else (0, 0)
        clock.subseconds = subseconds
        if active_clock is not None:
            stamp, elapsed = active_clock
            clock.restore(registers, 0)
            return min(30 * 86400 * 1000, pending + (elapsed if stamp == saved_at else 0))
        if len(data) > size:
            saved_at //= 1000
        now = int(time.time())
        if not 0 <= saved_at <= now:
            saved_at = now
        clock.restore(registers, now - saved_at)
        return 0

    def load_flash(self, minimum_offset):
        sectors = self.party_sectors()
        identity = FLASH_MAGIC + self.identity[len(MAGIC):]
        start = len(identity) + HASH_SIZE
        try:
            with self.flash_path.open("rb") as file:
                data = file.read(start + self.flash_limit // SECTOR_SIZE * FLASH_RECORD_SIZE + 1)
        except FileNotFoundError:
            return sectors
        payload = data[start:]
        if (len(data) < start or not data.startswith(identity) or len(payload) % FLASH_RECORD_SIZE
                or hashlib.sha256(payload).digest() != data[len(identity):start]):
            raise ValueError(f"{self.flash_path} has invalid Pix flash data")
        seen = set()
        for pos in range(0, len(payload), FLASH_RECORD_SIZE):
            offset, = struct.unpack_from("<I", payload, pos)
            if (offset % SECTOR_SIZE or not minimum_offset <= offset < self.flash_limit
                    or offset in seen):
                raise ValueError(f"{self.flash_path} has invalid Pix flash sector addresses")
            seen.add(offset)
            sectors[offset] = payload[pos + 4:pos + FLASH_RECORD_SIZE]
        if self.party:
            self.party_copy = b"".join(sectors[k] for k in self.party_sectors())
        return sectors

    def party_sectors(self):
        # Party stores its other 8 KiB copy immediately before the final
        # two sectors. Keep the existing flash sidecar layout on disk.
        if not self.party:
            return {}
        return {self.flash_limit - SAVE_SIZE + i: self.party_copy[i:i+SECTOR_SIZE]
                for i in range(0, SAVE_SIZE, SECTOR_SIZE)}

    def save_flash(self, sectors):
        if self.party:
            candidate = b"".join(sectors[k] for k in self.party_sectors())
            if valid_sector(candidate, PARTY_CHECKSUM_OFFSET):
                self.party_copy = candidate
            else:
                # Leave the live partial copy intact until programming ends.
                sectors = dict(sectors)
                sectors.update(self.party_sectors())
        payload = b"".join(struct.pack("<I", offset) + data for offset, data in sorted(sectors.items()))
        identity = FLASH_MAGIC + self.identity[len(MAGIC):]
        self._commit(self.flash_path, identity + hashlib.sha256(payload).digest() + payload)

    def save_clock(self, clock, pending=None):
        timestamp = int(time.time()) if pending is None else time.time_ns() // 1_000_000
        record = RTC_RECORD.pack(timestamp, bytes(clock.registers[:9]))
        if pending is not None:
            record += RTC_REPLAY.pack(pending, clock.subseconds)
        self._commit(self.rtc_path, self.identity + hashlib.sha256(record).digest() + record)

    def save_fault(self, report):
        self.write_atomic(self.fault_path, report.encode("utf-8"))

    @staticmethod
    def write_atomic(path, data):
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(dir=path.parent, prefix=path.name + ".",
                                             suffix=".tmp", delete=False) as file:
                temporary = file.name
                file.write(data)
                file.flush()
                os.fsync(file.fileno())
            # A Windows reader without FILE_SHARE_DELETE can transiently
            # block replacement. Keep the fully synced temporary file and
            # the previous save intact while waiting for the handle to close.
            for attempt in range(8):
                try:
                    os.replace(temporary, path)
                    break
                except OSError as error:
                    if getattr(error, "winerror", None) not in (5, 32, 33) or attempt == 7:
                        raise
                    time.sleep(0.005 * (1 << attempt))
        finally:
            if temporary is not None and os.path.exists(temporary):
                os.unlink(temporary)

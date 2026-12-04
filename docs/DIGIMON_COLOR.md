# Digital Monster Color

PocketTama runs Digital Monster Color Ver. 1 with its built-in GPCE4 core. Import a ZIP containing the 64 KiB internal ROM (internal_rom_221017a.bin) and 8 MiB SPI flash (dmc_v1_base.bin) from **V-Pet Library → New V-Pet → Color Digi**.

The core handles LCD output, buffered button input and PWM audio. It saves to gpce4.tamasave, including any pending catch-up time. Previous MAME saves stay on disk and cannot be loaded by this core.

The µ’nSP interpreter is adapted from MAME 0.289. [Third-party notices](../THIRD_PARTY_NOTICES.md)

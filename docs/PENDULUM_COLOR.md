# Digimon Pendulum Color

Development is paused until a matching Nature Spirits firmware pair is available for verification. The existing boot and register probes can be used with future dumps.

The first target is **Ver. 1 Nature Spirits**. The MAME machine list examined for this work contains Digital Monster Color as `digicolr` and had no Pendulum Color entry. A public board inspection reports a GPCE4064B, MX25L6433F SPI flash, ST7735SV LCD, a piezo buzzer and a readout of the internal MCU ROM. The boot probe needs the matching MCU ROM and SPI flash for the same model.

[MAME GPCE4 driver](https://github.com/mamedev/mame/blob/master/src/mame/handheld/generalplus_gpce4.cpp) · [Board inspection](https://www.reddit.com/r/MAME/comments/1smphcg/about_creating_emulator_of_my_own_based_on_mame/) · [GPCE4 refactoring](https://github.com/mamedev/mame/pull/15246)

## Check a firmware dump

The read-only checker expects a raw 8 MiB SPI flash dump and compares three documented SHA-256 hashes for Nature Spirits. It stops on a code-region mismatch and reports differences in the graphics and trailing regions. It records the size and hash of an optional MCU ROM, for which there is no verified reference. [DmcHashCheck reference data](https://github.com/GMMan/DmcHashCheck/blob/master/DmcHashCheck/HashChecker.cs)

```powershell
.\tests\penc1-firmware-check.ps1 -Flash .\build-digimon\penc1-flash.bin -McuRom .\build-digimon\penc1-mcu.bin
```

## Run the GPCE4 boot probe

```powershell
.\tests\gpce4-boot-probe.ps1 -Mame .\.tooling\mame\mame.exe -Flash .\build-digimon\penc1-flash.bin -McuRom .\build-digimon\penc1-mcu.bin
```

The probe temporarily uses the `digicolr` machine with local dumps. Copies, logs and LCD captures go into a run directory under `build-digimon`. The driver expects Digital Monster Color checksums and a 64 KiB MCU ROM. A Pendulum dump of a different size needs a matching ROM mapping.

The Digital Monster Color control produced six distinct non-solid frames in 12 emulated seconds and exited successfully. `-Trace` also records GPIO, SPI2, clock, timer, PWM and DAC access. The control recorded 1,500 Port A reads and 341,533 each of SPI2 transmit and receive accesses. It completed with tracing enabled. The motion sensor mapping needs a Pendulum firmware run or board measurements.

## First playable build criteria

1. Boot the original firmware in the GPCE4 driver and reach the clock.
2. Map A, B and C to the input pins read by the firmware.
3. Map simulated motion to a Windows key and, after checking sensor access, to the Callback accelerometer. Verify that training and battles count the movements.
4. Compare the LCD, sound and timing against original hardware.

Bandai documents shaking as an input for training and battles. Foxol lists the device family as supported. At the time of this investigation, the developer had announced a future core release and no public source repository was identified.

[Bandai manual](https://www.p-bandai.com/us/contents/div/2030/images/Digimon%20Pendulum%20Color_Web%20manual_EN%20%281%29.pdf) · [Foxol release notes](https://apps.apple.com/us/app/foxol/id6757157265) · [Developer announcement](https://www.reddit.com/r/digimon/comments/1w63v8a/i_made_a_dm_dmc_and_penc_emulator/)

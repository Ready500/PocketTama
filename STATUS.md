# Project status

The [README](README.md) lists the current devices and app features. Windows x64 builds have been tested. Testing on a physical Commodore Callback is still pending.

## Verification so far

- The Windows application built with Qt 5.15.2 and MinGW. The C smoke test ran on Windows and inside a 32-bit Linux guest. Linux variants were also compiled for x86_64, ARMv7 hard-float and ARM64.
- The Sailfish SDK 3.13.5 Build Engine produced an ARM64 RPM for Sailfish OS 5.1.0.11. The first SDK build exposed an incompatible Qt call in DLC installation. After the fix, the Windows Qt test suite passed all five tests in that run.
- On November 25, 2026, nine firmware images covering eight Color Tamagotchi profiles ran for 600 frames each on the native Windows host. All produced 128 × 128 LCD output without stopping the CPU. The tested English iDLE and P’s images required manual model selection. Two distinct English 4U+ images also booted.
- The English iDLE image reached the egg through clock, birthday and name setup. A saved game restored the same LCD frame, and the food menu could be opened and closed. Sound was audible on Windows.
- Digital Monster Color reached the Digi-Egg on Windows and in the ARM64 SDK. Nine 96 × 96 LCD captures matched pixel for pixel. [Digital Monster Color test notes](docs/DIGIMON_COLOR.md)
- The Tamagotchi P’s regression check covers both delayed foreground ticks during a minigame and catch-up after returning from the background.
- Gen 1, Gen 2, Angel and Digimon V1–V3 use the in-process Epson core. Their firmware archives also supply the LCD layout. Native classic saves are separate from legacy MAME saves.
- Connection V3 output adds third and fifth piezo harmonics while keeping the fundamental and note transition smoothing.

## Work still to verify

- Physical Callback installation, key codes, pixel ratio, suspend, audio, MCE behavior and the Active Cover.
- Sustained gameplay, audio latency, DLC, care notifications and multi-day timing with original firmware.
- Device-specific integration for the outer display, LEDs and flip mechanism.

[Testing guide](docs/TESTING.md) · [Upstream feature coverage](docs/FEATURE_PARITY.md)

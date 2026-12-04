# PocketTama

When I saw the Commodore Callback Phone, my mind immediatly went to Tamagotchi's. Playing these old-school devices on a "retro" inspired phone seems like a no brainer to me. 
I’m building this native, offline app for the Commodore Callback (Sailfish OS) and Windows x64, including VMs. Testing on a physical Callback is obviously still pending (Device hasn't been shipped yet. Hurry up commodore! :D )

[Download for Windows x64 (ZIP)](https://github.com/Ready500/PocketTama/releases/download/v0.2.0-rc52/PocketTama-0.2.0-RC52-Windows-x64.zip)

## Get started

1. [Build the app](docs/BUILD.md) or open a release version and bring your own firmware.
2. Open **V-Pet Library → ☰ → New V-Pet**, choose a model and import its firmware.
3. On Windows, **1–3** are A–C, **Esc** opens the menu and **F8** changes the window scale.

| Models | What to import |
| --- | --- |
| Tamagotchi Gen 1, Gen 2, Angel | Matching firmware ZIP |
| Tamagotchi Connection V3 | English US/EU 512 KiB BIN |
| Tamagotchi iD L, P’s, 4U, 4U+ | Matching firmware BIN |
| Digital Monster Ver. 1–3 | Matching firmware ZIP |
| Digital Monster Color Ver. 1 | Matching firmware ZIP |

Digimon Color runs directly in PocketTama. [Firmware and save details](docs/DIGIMON_COLOR.md)

The matching classic ZIPs for Gen 1, Gen 2, Angel and Digimon V1–V3 already include the LCD SVG. If you have only a raw BIN for one of these models, zip it with the matching SVG.

## Features

- A screenshot grid, separate saves and settings for each pet, and automatic reopening of the last pet.
- LCD colors, gradients and shadows on supported devices. Choose from the included backgrounds and Tamagotchi faceplates.
- Per-pet volume and optional Audio Smoothing.
- Catch-up for eligible time spent in the app. **Age Speed** offers 1× to 30× on Gen 1, Gen 2, Angel, Digimon V1–V3 and Color Tamagotchi. Hold **F6** for 30× with normal picture and sound timing.

## Emulator cores

| Devices | Core | PocketTama changes |
| --- | --- | --- |
| Tamagotchi iD L, P’s, 4U and 4U+ | Epson S1C33 core by maragotchi, via mameise’s Android port | Qt integration, audio output independent of rendering, RTC-based Age Speed and idle batching during catch-up. |
| Tamagotchi Gen 1, Gen 2 and Angel | Epson E0C6 via TamaLIB | In-process LCD segment rendering, native saves, piezo audio, Angel tap input and Age Speed through the 1 Hz clock interrupt. |
| Tamagotchi Connection V3 | SPLB32 via Paramix Studio V3Emu, based on BrickEmuPy | LCD matrix and menu segments, EEPROM saves, smoothed piezo audio and batched catch-up. |
| Digital Monster Ver. 1–3 | Epson E0C6 via TamaLIB, with Paramix Studio V1Emu as an input and buzzer reference | Digimon-specific interrupts and buzzer support, English LCD labels, native saves and Age Speed through the 2 Hz clock interrupt. |
| Digital Monster Color Ver. 1 | **PocketTama’s GPCE4 core**, with a µ’nSP CPU interpreter adapted from MAME 0.289 | Replaces the separate MAME process. Adds buffered input, LCD output, PWM audio, native saves and catch-up to the main app. |


## Thanks

I’ve built on work from maragotchi, mameise, Jean-Christophe Rona, azya52 and the MAME project. Special thanks to the Tama community for documenting these devices and keeping them playable. [Third-party notices](THIRD_PARTY_NOTICES.md) · [GPL v3 or later](LICENSE)

## AI assistance

I developed PocketTama with help from large language models (LLMs). [My thoughts on AI](https://ready500.baudweb.com/blog/aboutai.html)

# TamaEMU Ultimate

I wanted one place to keep my Tamagotchi and Digimon and pick up where I left off. I’m building this native, offline app for the Commodore Callback (Sailfish OS) and Windows x64, including VMs. Testing on a physical Callback is still pending.

## Get started

1. [Build the app](docs/BUILD.md) and bring your own firmware.
2. Open **V-Pet Library → ☰ → New V-Pet**, choose a model and import its firmware.
3. On Windows, **1–3** are A–C, **Esc** opens the menu and **F8** changes the window scale.

| Models | What to import |
| --- | --- |
| Tamagotchi Gen 1, Gen 2, Angel | Matching firmware ZIP |
| Tamagotchi Connection V3 | English US/EU 512 KiB BIN |
| Tamagotchi iD L, P’s, 4U, 4U+ | Matching firmware BIN |
| Digital Monster Ver. 1–3 | Matching firmware ZIP |
| Digital Monster Color Ver. 1 | Matching firmware ZIP |

The portable Windows ZIP includes the Digimon Color backend. If you build from source, see the [MAME backend instructions](docs/DIGIMON_COLOR.md).

The matching classic ZIPs for Gen 1, Gen 2, Angel and Digimon V1–V3 already include the LCD SVG. If you have only a raw BIN for one of these models, zip it with the matching SVG.

## Features

- A screenshot grid, separate saves and settings for each pet, and automatic reopening of the last pet.
- LCD colors, gradients and shadows on supported devices. Builds with artwork let you choose from their included backgrounds and Tamagotchi faceplates.
- Per-pet volume and optional Audio Smoothing.
- Catch-up for eligible time spent in the app. **Age Speed** offers 1× to 30× on Gen 1, Gen 2, Angel, Digimon V1–V3 and Color Tamagotchi. Hold **F6** for 30× with normal picture and sound timing.

## Thanks

I’ve built on work from maragotchi, mameise, Jean-Christophe Rona, azya52 and the MAME project. Special thanks to the Tama community for documenting these devices and keeping them playable. [Third-party notices](THIRD_PARTY_NOTICES.md) · [GPL v3 or later](LICENSE)

## AI assistance

I developed TamaEMU Ultimate with help from large language models (LLMs). [My thoughts on AI](https://ready500.baudweb.com/blog/aboutai.html)

# TamaEMU Ultimate

I wanted one place to keep my Tamagotchi and Digimon, switch between them, and pick up where I left off. I’m building TamaEMU Ultimate for the Commodore Callback with Sailfish OS and for Windows x64, including Windows VMs. It runs natively and works offline with your own firmware.

## Which pets can I play?

| In the library | Models | What to import |
| --- | --- | --- |
| Classic Tama | Tamagotchi Gen 1, Gen 2, Angel | Matching firmware ZIP |
| Classic Tama | Tamagotchi Connection V3 | English US/EU 512 KiB BIN |
| Color Tama | Tamagotchi iD L, P’s, 4U and 4U+ | Matching firmware BIN |
| Classic Digi | Digital Monster Ver. 1–3 | Matching firmware ZIP |
| Color Digi | Digital Monster Color Ver. 1 | Matching firmware ZIP |

For Gen 1, Gen 2, Angel and Digital Monster Ver. 1–3, the matching firmware ZIP already includes the LCD SVG. If you only have a raw `.bin` dump for one of these models, put it and the matching LCD SVG in a ZIP before importing.

Classic devices and Color Tamagotchi run directly in the app. I use MAME for Digital Monster Color. I still need to test on a physical Callback. [Callback compatibility notes](docs/CALLBACK_COMPATIBILITY.md)

## A few things I wanted in the app

- **A library that remembers where I left off.** Each pet has its own save and settings. I use a grid of screenshots so you can spot the pet you want. The app opens the last pet you played. Save and pause from the in-game menu. Create, reset or erase pets from the library.
- **An LCD that feels like the handheld.** On monochrome models you can choose colors and gradients, with shadows on supported devices. In builds that include artwork, you can choose from the included backgrounds and Tamagotchi faceplates.
- **Volume per pet.** I added a volume setting for each device and an optional **Audio Smoothing** switch in App Settings.
- **Less waiting.** Age Speed goes from 1× to 30× on Gen 1, Gen 2, Angel, Digimon V1–V3 and Color Tamagotchi. Hold **F6** for a temporary 30× boost. The picture and sound keep their usual pace. When you switch pets, the one you return to catches up on time spent while the app was active or background emulation was enabled.

## Try it

1. Build the app for your platform. [Build and installation guide](docs/BUILD.md)
2. Open **V-Pet Library → ☰ → New V-Pet**, pick your model and import your firmware.
3. On Windows, use **1**, **2** and **3** for A, B and C. **Esc** opens the menu and **F8** toggles the window scale.

Bring your own firmware. The repository has no ROMs or save files, and you can build it without the optional artwork.

## Thanks

I’ve built on work from maragotchi, mameise, Jean-Christophe Rona, azya52 and the MAME project. Special thanks to the Tama community for all the work you’ve put into documenting these little devices and keeping them playable. [Third-party notices](THIRD_PARTY_NOTICES.md)

I’m sharing the project under the GNU GPL v3 or later. I’m working on it independently of Bandai, Commodore and Jolla. [License](LICENSE)

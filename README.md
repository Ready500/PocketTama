# TamaEMU Ultimate

**Play and manage your Tamagotchi and Digimon virtual pets in one app.** TamaEMU Ultimate is an independent project by **Ready500**, built for Sailfish OS on the Commodore Callback and for Windows x64, including Windows VMs. The app runs natively and plays your locally supplied firmware offline.

## Supported devices

| Library category | Devices | Firmware to import |
| --- | --- | --- |
| Classic Tama | Tamagotchi Gen 1, Gen 2, Angel | Matching ZIP with the ROM and LCD SVG |
| Classic Tama | Tamagotchi Connection V3 | English US/EU 512 KiB BIN |
| Color Tama | Tamagotchi iD L, P’s, 4U and 4U+ | Matching firmware BIN |
| Classic Digi | Digital Monster Ver. 1–3 | Matching ZIP with the ROM and LCD SVG |
| Color Digi | Digital Monster Color Ver. 1 | Matching firmware ZIP |

Classic devices and Color Tamagotchi run in-process. Digital Monster Color uses a separate MAME backend. Physical Callback compatibility is still pending hands-on testing.

## What you can do

- **Keep several pets in one library.** Browse a grid of saved thumbnails or switch to list view. The app opens the last pet you used. Each pet has its own save and settings.
- **Play and manage saves.** Use the in-game menu to save or pause. Create, reset or erase pets from the library menu.
- **Customize the display.** Choose monochrome LCD colors and gradients, with optional LCD shadows on supported models. Compatible local artwork adds backgrounds and Tamagotchi faceplates.
- **Adjust audio.** Set volume per pet and enable optional Audio Smoothing in App Settings.
- **Change the pace.** Age Speed offers 1×, 2×, 4×, 10× and 30× on classic Tamagotchi Gen 1, Gen 2 and Angel, Digimon V1–V3, and Color Tamagotchi. Hold **F6** for a temporary 30× boost. Video and audio keep their normal timing.
- **Switch pets without losing in-app time.** On return, a pet catches up on time accumulated while the app was active or approved background emulation was running.

## Get started

1. Build the app for your platform using the [build and installation guide](docs/BUILD.md).
2. Open **V-Pet Library → ☰ → New V-Pet**, choose a category and select your model.
3. Import your matching firmware. On Windows, **1**, **2** and **3** are A, B and C, and **Esc** opens the menu. **F8** toggles the window scale.

Firmware, save data and optional local artwork are supplied separately by the user. The public source builds without the local artwork bundle. See [Callback compatibility](docs/CALLBACK_COMPATIBILITY.md) for platform details.

## Credits and license

TamaEMU Ultimate builds on the work of maragotchi, mameise, Jean-Christophe Rona, azya52, the MAME project and the wider Tama community. See the [third-party notices](THIRD_PARTY_NOTICES.md) for upstream projects and their licenses.

Project source is licensed under the [GNU GPL v3 or later](LICENSE). This project is independent of Bandai, Commodore and Jolla.

# PocketTama

I wanted to carry my Tamagotchi and Digimon on a phone that feels a little like the devices I grew up with. PocketTama runs their firmware offline on the **Commodore Callback** with Sailfish OS. An Android preview is available for ARM64 phones and tablets.

**[Download RC137 for Callback · aarch64 RPM](https://github.com/Ready500/PocketTama/releases/download/v0.2.0-rc137/harbour-pockettama-0.2.0-0.137.rc137.aarch64.rpm)** · [Release notes](https://github.com/Ready500/PocketTama/releases/tag/v0.2.0-rc137) · [Build from source](docs/BUILD.md)

**[Download Android RC137 Preview 03 · ARM64 APK](https://github.com/Ready500/PocketTama/releases/download/android-v0.2.0-rc137-preview03/PocketTama-RC137-Android-Preview03-arm64.apk)** · [Android setup and source](android/README.md)

> **Firmware required.** Bring your own firmware for each model. The app and this repository contain no device firmware. Install the RPM or APK, open **V-Pet Library → ☰ → New V-Pet**, choose the matching device and import its file. Keep that file in place.

## Features

- **Pix camera** — Take photos in-game with the front or rear camera. You can mirror the selfie view, too.
- **Pix care notifications** — Get a local alert when your pet is hungry or wants to play. Turn reminders on or off for each pet.
- **Pix clock sync** — Match the in-game clock to your phone, or leave sync off if your pet keeps different hours.
- **Background play** — Smart checks in periodically while your Pix sleeps. Forced asks Sailfish to keep the app awake. Off pauses background play.
- **Classic backgrounds** — Pick a backdrop for your Tamagotchi or Digimon and adjust how much of it shows through the LCD.
- **Classic LCD colors** — Choose the screen tint and turn pixel shadows on or off.
- **V-Pet Library** — Pick a pet by its screenshot. Each one keeps its own save and settings.

## Devices

<table>
<tr><th>Tamagotchi Pix</th><th>Tamagotchi Pix Party</th></tr>
<tr><td align="center"><img src="docs/screenshots/pix.png" alt="Pix pet in the living room" width="216"></td><td align="center"><img src="docs/screenshots/pix-party.png" alt="Pix Party pet sitting at the dining table" width="216"></td></tr>
</table>

<table>
<tr><th>Classic · Gen 1</th><th>Classic · Angel</th><th>Classic · Connection V3</th></tr>
<tr><td><img src="docs/screenshots/gen-1.png" alt="English Tamagotchi Gen 1" width="180"></td><td><img src="docs/screenshots/angel.png" alt="Japanese Tamagotchi Angel" width="180"></td><td><img src="docs/screenshots/connection-v3.png" alt="Connection V3 excellent result" width="180"></td></tr>
<tr><th>Color · iD L</th><th>Classic · Digital Monster Ver. 3</th><th>Digital Monster Color Ver. 1</th></tr>
<tr><td><img src="docs/screenshots/id-l.png" alt="Tamagotchi iD L load screen" width="180"></td><td><img src="docs/screenshots/digital-monster-3.png" alt="Digital Monster Ver. 3 on a mountain backdrop" width="180"></td><td><img src="docs/screenshots/digital-monster-color.png" alt="Digital Monster Color on a grassy field" width="180"></td></tr>
</table>

The gallery includes full app screenshots and individual LCD captures.

## Emulator cores and firmware

| Family | Models and files | Core and features |
| --- | --- | --- |
| **Pix / Pix Party** | Pix, Pix Wave 2 and Pix Party · matching raw 8 MiB flash dump or ZIP containing `25q64.u5` at its root | [PocketTama Cortex-M3](backends/tamagotchi-pix) in C for the Sonix SNC7320A, with a Python worker. LCD, camera, touch gestures, audio, RTC alarms and care calls. |
| **Classic Tamagotchi** | Gen 1, Gen 2 and Angel · ZIP with matching ROM and LCD SVG | Epson E0C6 via TamaLIB. Segment rendering, piezo audio, Angel tap input and Age Speed via the 1 Hz interrupt. |
| **Classic Tamagotchi** | Connection V3 · English US/EU 512 KiB BIN | SPLB32 via Paramix Studio V3Emu and BrickEmuPy. LCD matrix, menu segments, EEPROM saves and batched catch-up. |
| **Color Tamagotchi** | iD L, P’s, 4U and 4U+ · matching BIN | Epson S1C33 by maragotchi via mameise’s Android port. Independent audio output, RTC-based Age Speed and idle batching. |
| **Classic Digimon** | Digital Monster Ver. 1–3 · ZIP with matching ROM and LCD SVG | Epson E0C6 via TamaLIB, with Paramix Studio V1Emu as a reference. Digimon interrupts, buzzer and Age Speed via the 2 Hz interrupt. |
| **Color Digimon** | Digital Monster Color Ver. 1 · [ZIP with internal ROM and SPI flash](docs/DIGIMON_COLOR.md) | PocketTama GPCE4 with a µ’nSP interpreter adapted from MAME 0.289. Buffered controls, LCD, PWM audio, saves and catch-up. |

## Pix care calls on Callback

For screen-off reminders, select your Pix, turn **Keep LCD On** off, choose **Run in Background → Smart** and enable **Care Notifications** in the pet’s settings. Minimize PocketTama with that pet selected. Closing the app ends background processing.

The Pix firmware gives you **15 minutes of active countdown time** to respond to hunger or low happiness. Feeding and playing address separate needs. If both are active you can receive one combined reminder, but each still has its own deadline. Opening the notification alone does not meet either need.

PocketTama sends local Sailfish notifications. During catch-up it holds messages until it can check which calls are still open. Turn **Care Notifications** off to silence reminders for that pet. Its care timers continue.

### Run in Background

| Mode | What happens when you leave the app |
| --- | --- |
| **Off** | The selected Pix stops running in the background. Its clock mode determines what it catches up on return. |
| **Smart** | While the Pix waits for an RTC alarm, Sailfish can suspend and periodically wake the app to check elapsed time. The OS may delay a check. |
| **Forced** | Requests continuous keep-alive while PocketTama runs. The emulated pet can still sleep. Expect higher battery use. |

Smart uses periodic wake-ups specifically during supported Pix sleep. Other active sessions can still use keep-alive. Neither mode restarts a terminated app. Screen-off notification timing still needs verification on a physical Callback.

### Pix clock settings

**Real Time** counts elapsed wall time. **Application Time** counts time credited by the app clock. **Freeze** skips catch-up for time away. These settings are separate from playback speed.

In **Real Time**, enable **Sync Device Clock** to follow the phone’s local calendar and time. A new Pix starts with the local clock. For existing pets, a clock running behind catches up by running the board faster. A clock running ahead slows gradually. The same rules apply when daylight saving time changes. The emulator keeps CPU, peripheral and RTC timing together and checks firmware alarms during sleep.

Leave sync off for a custom calendar. Check the date before enabling it, as care deadlines can expire during catch-up. RC137 ignores sync differences over 30 days and caps ordinary catch-up at 30 days.

## Thanks

I’ve built on work from maragotchi, mameise, Jean-Christophe Rona, azya52 and the MAME project. Special thanks to the Tama community for documenting these devices and keeping them playable. [Third-party notices](THIRD_PARTY_NOTICES.md) · [GPL v3 or later](LICENSE)

## AI assistance

I developed PocketTama with help from large language models (LLMs). [My thoughts on AI](https://ready500.baudweb.com/blog/aboutai.html)

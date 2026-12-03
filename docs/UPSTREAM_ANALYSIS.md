# Upstream analysis

The port started from [TamaEmu Android at 4cd580a](https://github.com/mameise/TamaEmu_Android/tree/4cd580a009268d05b3002ae93f4a52918e1c50ca). The Android port credits maragotchi for the C core and identifies the license as GPL-3.0-or-later. The upstream notices remain in the repository.

| Area | Source and findings |
| --- | --- |
| CPU and memory | `cpu.c` decodes instructions in `cpu_step`. `mem.c` maps NOR flash, RAM and MMIO. |
| Profiles | `device.c` provides `ps`, `idl`, `id`, `id-melody`, `4u` (4U+), `4u-plain` (4U), `plus-color` and `plus-color-hexa`. |
| Boot and firmware detection | The host initializes the profile and oscillator, loads flash, and resets or restores the core. `dlc_device_of_image` checks known reset vectors at offset 0 or 0x400000, depending on dump size. |
| LCD | `lcd_render` produces 128 × 128 words with the observed layout 0xFFRRGGBB. |
| Input | `periph_buttons` maps bits 0–2 to A–C and sets interrupt flags. The native host handles physical press and release events directly. |
| Timing | The Android host advances in 1/60-second slices. `periph.c` accounts for clock changes, RTC and interrupts. The original Android catch-up shortcut scaled the RTC by 5 or 60. |
| Audio | `ToneEv` records tone transitions. The original host converts cycle timing to PCM. The native app uses Qt Multimedia for output. |
| Save formats | Android stores a NOR dump with optional RAM and core state files. Core snapshots depend on ABI, padding, byte order, build ID and layout. |
| DLC and linking | `dlc.c` parses payloads and routes flash writes. `pn512.c`, `nfcpeer.c`, `link.c` and `periph.c` handle transport and emulated IR/NFC. |
| Android host | The original app uses Gradle, NDK, CMake and JNI, with a service, widget and notifications. The native host is in `src/`. |

The native catch-up path advances the firmware's timers at their regular simulated rate. User-selected Age Speed is a separate live-play setting.

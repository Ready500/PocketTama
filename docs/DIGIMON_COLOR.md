# Digital Monster Color Ver. 1

## Reproduce the reference test

The Windows reference used MAME 0.289 with the `digicolr` machine, `internal_rom_221017a.bin` (64 KiB) and `dmc_v1_base.bin` (8 MiB SPI flash). Both SHA-1 hashes matched the driver, and `-verifyroms` passed. Keep the local `digicolr.zip` in a `roms` directory under a separate working directory.

```sh
mame -verifyroms digicolr -rompath roms
mame digicolr -rompath roms -noreadconfig -video none -sound none -nothrottle -seconds_to_run 12 -autoboot_delay 0 -autoboot_script /path/to/tests/digicolr-mame-probe.lua -snapshot_directory snap
```

The Lua probe reads the visible 96 × 96 LCD area and sends A, B and C to the emulated PORTA inputs.

| Frame | Observed state |
| --- | --- |
| 60 | Boot logo |
| 120 | C opens the clock setup at 0:00 |
| 200 | A changes the hour to 1:00 |
| 260 | B changes the minute to 1:01 |
| 320 | C confirms and the Digi-Egg appears |
| 480 | The Digi-Egg animation advances |

MAME exited successfully after 12 emulated seconds. Windows reported XInput discovery warnings. The Lua inputs reached their emulated targets directly.

## Standalone Qt viewer

The experimental viewer in `backends/digicolr` starts a compatible MAME build, displays the 96 × 96 framebuffer at integer scale, and maps 1/2/3 to A/B/C.

```sh
digicolr-viewer /absolute/path/to/mame /absolute/path/to/roms
```

Use `--probe 2` for a headless run that exits after two distinct LCD frames. On Windows the viewer defaults to OpenGL with double buffering and swap interval 1, subject to driver support. `--software` selects the QWidget renderer. `--probe-vsync` verifies that at least one frame was presented by OpenGL.

The Windows probe compared the rendered RGB pixels with the two source frames. The ARM64 Sailfish SDK also delivered both frames and shut down MAME through the pipe. A separate C/A/B/C protocol test exchanged 180 messages and produced 13 different LCD frames. The viewer RPM includes its Lua script. Supply the MAME binary and ROM archive separately.

## LCD and timing measurements

The renderer samples a 96 × 96 RGB565 viewport directly from the emulated ST7735 to avoid frames containing a mix of old and new LCD rows. The Lua sampler checks every emulated millisecond and publishes the contents after three unchanged samples. Sleep and display-off produce black frames.

- In 1,260 emulated frame intervals covering startup, clock and menu, none of 37 emitted frames matched any of the 17 raw frames identified as mixed. The protocol delivered 46 PWM pulses.
- Asynchronous input writes the button mask atomically. During a 250 ms artificial pause in reading output, eight ticks buffered. In synchronous mode those ticks required a further 151 ms after the pause.
- Sending only changed RGB565 rows reduced traffic from 1,481,200 to 289,450 bytes over 720 ticks. All 20 image changes matched pixel for pixel at the same tick, and all 33 tone pulses were preserved.
- Disabling MAME's idle sleep reduced the longest timing gaps from 45.6 and 34.9 ms to 23.6 and 26.1 ms in two Windows comparisons. This can increase CPU load. During the tested scroll, frames generally changed every two emulation ticks.

Normal playback targets 1× with automatic frameskip and monitor refresh adaptation disabled. `--timing-report` measures each 300-tick window against a monotonic clock. The first two Windows OpenGL windows measured 91.97% and 94.04% of real time. The driver uses a nominal 60 Hz LCD and a 96 MHz GPCE4 clock as approximations, along with fixed Timer A, Timer C and SPI2 rates. Hardware timing remains unverified.

## Windows PWM probe

Button presses in the tested firmware wrote Timer B reload `e845` and enabled PWM0 with `02ff` for about 82.5 ms. The Windows probe `--probe 2 --probe-audio` submitted an 82,498 µs pulse through WinMM after the firmware ended it. The estimate of about 3.95 kHz assumes a 24 MHz timer base. Its frequency and waveform still need comparison with a physical device.

## MAME patches and sleep catch-up

For the patched backend, apply these files from `backends/digicolr/` in order:

1. `mame-unsp-cached-fetch.patch`
2. `mame-gpce4-irq-levels.patch`
3. `mame-gpce4-catchup.patch`
4. `mame-gpce4-catchup-timer-a.patch`
5. `mame-gpce4-sleep-replay.patch`

The first two use MAME's instruction address cache and update IRQ lines only on level changes. For Windows with MSYS2 UCRT64, `mame-windows-ucrt-audio-guids.patch` supplies audio symbols at link time. The Sailfish build script applies the ARM64 patches.

The fast sleep replay is limited to the verified English Ver. 1 archive and a recognized sleep state. If the backend cannot confirm the replay, the app restarts catch-up from the previous save using the regular path.

## Build the ARM64 backend

The build used MAME 0.289 at commit `f34f02505e32c1993c6a782b6814232cbfc74e36` and the SailfishOS-5.1.0.11-aarch64 target. SDL output needs SDL2-devel and SDL2_ttf-devel. Fontconfig and EGL come from the SDK target. In the NO_X11 branch of `scripts/src/3rdparty.lua`, the local build sets `WL_EGL_PLATFORM=1` for BGFX to use Wayland EGL types.

```sh
make -j2 linux SUBTARGET=digicolr \
  SOURCES=src/mame/handheld/generalplus_gpce4.cpp \
  OSD=sdl TARGETOS=linux ARCHITECTURE= PLATFORM=arm64 PTR64=1 LAYOUTS= \
  NO_X11=1 NO_USE_XINPUT=1 NO_OPENGL=1 NO_USE_MIDI=1 NO_USE_PORTAUDIO=1 \
  NO_USE_PULSEAUDIO=1 NO_USE_PIPEWIRE=1 USE_QTDEBUG=0 USE_PCAP=0 USE_TAPTUN=0 \
  SYMBOLS=0 OPTIMIZE=1 NOWERROR=1
```

Use a regular relative build directory. On the tested Windows host the older 32-bit SDK VM exposed about 3.5 GiB RAM. Four compiler jobs made the VM temporarily unreachable, and the build resumed with two. To reduce Lua compiler memory, that build temporarily used `#pragma GCC optimize("O0")` at the start of `luaengine.cpp`, plus the following rule in a file loaded through MAKEFILES.

```make
obj/Release/src/frontend/mame/luaengine.o: private override ALL_CXXFLAGS += --param=ggc-min-expand=5 --param=ggc-min-heapsize=32768
```

The output `build-digimon/digicolr-mame-aarch64` is a dynamically linked AArch64 Linux ELF. The 12-second QEMU user-mode run in the SDK validated both ROMs, reached the Digi-Egg at the end of the C/A/B/C sequence and matched all nine Windows LCD captures. It depends on SDL2, SDL2_ttf, EGL, Fontconfig and FreeType. SHA-256 of the tested binary:

```text
d0c84b68a520a37209c52f36b388dc05eb7e612c112a380392a961fe9864033e
```

The main app uses the separate GPCE4 MAME backend for Digital Monster Color. Physical Callback validation, external connections and Pendulum Color remain open.

[MAME driver](https://github.com/mamedev/mame/blob/mame0289/src/mame/handheld/generalplus_gpce4.cpp) · [MAME 0.289 release](https://github.com/mamedev/mame/releases/tag/mame0289) · [MAME Lua input reference](https://docs.mamedev.org/luascript/ref-input.html)

# Digital Monster Color backend

Digital Monster Color Ver. 1 uses the GPCE4 driver from [MAME 0.289](https://github.com/mamedev/mame/tree/mame0289). Supply your own matching firmware ZIP. The default MAME path is `engine/mame.exe` beside the Windows application or `/usr/libexec/harbour-tamaemu/mame` on Sailfish and Linux. Set `TAMA_DIGIMON_ENGINE` to use a different executable.

For Sailfish ARM64, run [build-sailfish-mame.sh](../backends/digicolr/build-sailfish-mame.sh) from a MAME 0.289 source checkout in the SDK shell. The build needs SDL2 and SDL2_ttf development packages, EGL and Fontconfig.

For a Windows build, apply the following patches from [the backend directory](../backends/digicolr) in order, then build MAME's `generalplus_gpce4` driver. The UCRT64 toolchain also uses `mame-windows-ucrt-audio-guids.patch`.

1. `mame-unsp-cached-fetch.patch`
2. `mame-gpce4-irq-levels.patch`
3. `mame-gpce4-catchup.patch`
4. `mame-gpce4-catchup-timer-a.patch`
5. `mame-gpce4-sleep-replay.patch`

[Application build instructions](BUILD.md) · [Third-party notices](../THIRD_PARTY_NOTICES.md)

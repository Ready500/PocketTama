# Classic Digital Monster

Digital Monster Ver. 1 (1997) and Ver. 2 and 3 (1998) run in the native Epson core. Import the matching `digimon.zip`, `digimonv2.zip` or `digimonv3.zip`. Each includes the original ROM and `digimon.svg`, which supplies the LCD segment layout. External linking is outside the current app integration.

## English LCD labels

The English presentation replaces matching LCD labels in the rendered output. It keeps the original ROM and save data intact. Ver. 1 offers a choice between the original presentation and **English (Beta)**.

[Graphics format analysis](https://github.com/willmcginnis/digimon-vpet-1997-disassembly/blob/main/article/README.md#sprites-are-code)

## Earlier MAME reference tests

MAME 0.289 with the `hh_e0c6200` driver emulates the Epson E0C6S48. All three original archives passed its ROM validation. The Lua probe in `tests/digimon-classic-probe.lua` recorded ten active LCD states per model through the Digi-Egg and detected audio transitions on each model.

The standalone Windows launcher in `backends/digimon-classic/` uses left Ctrl, left Alt and Space for A, B and C by default. Tab opens the MAME input menu. MAME saves its own state per version on normal exit.

[MAME driver](https://github.com/mamedev/mame/blob/mame0289/src/mame/handheld/hh_e0c6200.cpp) · [MAME keyboard controls](https://docs.mamedev.org/usingmame/defaultkeys.html)

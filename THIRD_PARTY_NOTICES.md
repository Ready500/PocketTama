# Third-party notices

The Digivice GPL191X and GPL191Xsound modules are from BrickEmuPy by azya52,
revision f897f61fb374ed756118e023133d4bbd79fe9e7c, under CC0 1.0 Universal.
The LCD bit maps derive from the segment coordinates of its corresponding
device definitions. See backends/digivice/brickcore/COPYING.BrickEmuPy.

The S1C33 emulator was written by [maragotchi](https://github.com/maragotchi/tamaemu).
The C core and DLC files in vendor/ are copied from
[mameise's Android port](https://github.com/mameise/TamaEmu_Android/tree/4cd580a009268d05b3002ae93f4a52918e1c50ca).
The upstream README identifies the licence as GNU GPL version 3 or later.
The upstream COPYING text is retained as LICENSE. Source notices and the
Android port's record of core changes remain in vendor/.

The Sailfish host code derives its frame scheduling, audio synthesis, and
attention tone detection from the Android port. Qt and Sailfish modules are Sailfish system dependencies. The Windows package
includes the Qt runtime and plugins it needs. Firmware
and Android binaries are not distributed. Tamagotchi is a trademark of its
respective owner. This port is independent of Bandai, Commodore and Jolla.

Earlier PocketTama releases used the MAME 0.289 `generalplus_gpce4` driver
for Digimon Color. The MAME `hh_e0c6200` driver served as a reference for the
classic devices. Users supply classic LCD artwork with their firmware archives.

The standalone GPCE4 core's µ’nSP interpreter is adapted from
[MAME 0.289's interpreter](https://github.com/mamedev/mame/tree/mame0289/src/devices/cpu/unsp)
by Segher Boessenkool, Ryan Holtz and David Haywood, under GPL-2.0-or-later.
The GPCE4 and board wiring were modeled using the corresponding MAME
reference driver. The µ’nSP flag and segmented-address definitions in
`backends/digicolr/unsp.h` are adapted from Ryan Holtz's BSD-3-Clause
`unspdefs.h`. See `backends/digicolr/LICENSE.unspdefs`.

The native Tamagotchi Connection V3 core comes from
[Paramix-Studio V3Emu](https://github.com/mameise/Paramix-Studio/tree/b114ca49ea1d5a15b11776be0af9563bcff77798/v3),
a GPL-licensed C port by mameise of the CC0 BrickEmuPy SPLB32 and EEPROM
implementations by azya52. The original source files and licence are in
`vendor/connection-v3`.

Tamagotchi Gen 1, Gen 2 and Angel, and Digimon V1–V3 use [TamaLIB by Jean-Christophe Rona](https://github.com/jcrona/tamalib)
(revision ce304d55f9a73c60232ce3f552e7983db3fa399c, GPL-2.0-or-later).
The source files and license are in `vendor/tamalib`. The app drives the core
directly and imports the LCD artwork from the user's firmware archive.

The classic device ZIP reader uses [miniz 3.0.2](https://github.com/richgel999/miniz/tree/3.0.2)
under its MIT license. The source and license are in `vendor/miniz`.

The classic Digimon input interrupt and one-shot buzzer fixes follow [Paramix Studio V1Emu](https://github.com/mameise/Paramix-Studio/tree/b114ca49ea1d5a15b11776be0af9563bcff77798/v1).

The classic Digimon English LCD labels reference the [Bandai Digital Monster
Ver.20th manual](https://www.bandai.com/amfile/file/download/file/53/product/1276001/)
and [Will McGinnis's firmware analysis](https://github.com/willmcginnis/digimon-vpet-1997-disassembly).
The Connection icon sheet was supplied from Bandai's manual. The background
images were supplied for this project. The upstream authors of the supplied
backgrounds are not recorded in the repository.

The optional faceplates are the user-supplied files from [JellySnacks's
Official Tamagotchi/Bandai Artwork - Edited collection](https://jellysnacks.carrd.co/#freebies).
JellySnacks distinguishes that collection from its own original designs in
its Usage Policy & Copyright Notice. The original artwork is credited to
Bandai and the edits to JellySnacks.

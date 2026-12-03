# Testing

## Automated tests

Configure each qmake project in a separate build directory.

| Project | Run after building | Coverage |
| --- | --- | --- |
| `tests/core-smoke.pro` | `./core-smoke` | Synthetic S1C33 program, invalid firmware, iD L boot vector, CPU timing, input combinations, LCD colors, state and format errors. |
| `tests/qt-smoke.pro` | `QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software ./qt-smoke` | Worker and QML with synthetic firmware, key events, 384 × 384 at DPR 1, 480 × 480 in Maximum Display, integer scaling at DPR 1.25, profiles, backups, integrity and save round trips. |

Deterministic time-reference tests cover 10 minutes, 1 hour, 8 hours, 24 hours and 3 days, along with a backward clock change, UTC offsets and the 30-day cap. Multi-day gameplay still needs firmware-level tests.

## Optional iDLE firmware test

Run the `realFirmware` case in the Qt test executable. Set `TAMA_TEST_ROM` to an English iDLE dump and `TAMA_TEST_OUTPUT` to an existing directory for numbered LCD captures. Set `TAMA_TEST_KEYS` to the input sequence. Use 1, 2 and 3 for A, B and C and a period to wait two seconds.

The test imports through the controller, sends keys to the QML window, and checks that a controller restart restores the saved LCD frame. It uses a temporary profile. Sequence `1212.222222222222222.11123` reached the egg from reset. Sequence `2.1123` opened a saved game, showed FRIDGE / MEAL / SNACK and left the menu. The core produced sound events. Audio latency was not measured.

## Device checks still pending

- Compare longer continuous runs with suspend and catch-up, including needs, age, RTC and firmware events.
- Build and install the Sailfish RPM, then test launcher, Sailjail permissions, Active Cover, notifications and audio.
- On Callback hardware, measure display scaling, held and simultaneous keys, flip transitions, suspend, CPU use, memory use, audio underruns and battery drain.
- Exercise interrupted saves, repeated profile switches, sustained audio and longer gameplay across models.

# Architecture

- **C core.** `vendor/core` contains the CPU, memory map, LCD, RTC, inputs, timers, flash and device definitions. `src/session.c` initializes profiles and executes accumulated 60 Hz time slices.
- **Worker.** The worker owns emulator state and audio output. The QObject controller submits queued jobs. The worker publishes changed LCD frames and limits background cover updates to one frame per second.
- **QML.** Desktop and Sailfish share the keyboard-driven menu and LCD layout. Tests check logical sizing against device pixel ratio (DPR), panel dimensions and physical window width. Sailfish supplies the application window, active cover and notifications.
- **Storage.** Each profile has a UUID and a private copy of its ROM and save. A process lock prevents concurrent writes. QSaveFile writes snapshots atomically, and an explicit import archives the previous state.
- **Snapshots.** The TAMASF01 header records UTC milliseconds, pending time and the firmware SHA-256. The payload includes flash and an ABI-dependent core snapshot, with SHA-256 verification. Exchange saves between trusted installations of compatible versions.
- **Time.** Linux CLOCK_BOOTTIME includes suspend while the process runs. The application clock tracks which intervals count toward catch-up across profile switches and restarts. Elapsed time is capped at 30 days. Manual pause stops the active device.
- **Audio.** Qt Multimedia consumes bounded PCM blocks derived from core sound events. Larger catch-up runs suppress live output. Physical-device listening and underrun measurements are pending.

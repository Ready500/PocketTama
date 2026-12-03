# Upstream feature coverage

| Feature | Native implementation |
| --- | --- |
| Eight Color Tamagotchi profiles | C core with CPU, LCD, RTC, flash and input support. Hardware-level gameplay validation is ongoing. |
| Sound | Qt Multimedia plays PCM derived from emulated tone events. Physical-device latency and audio output still need measurement. |
| Library and saves | Profiles, automatic restore, backups and native snapshot import/export. |
| Flash transfer | Model-checked NOR flash transfer is distinct from a full live snapshot. |
| DLC | Single local file installation through upstream routing and flash handling. Slot management, bulk import and validation with real payloads remain open. |
| Visits and link features | The C core contains TCP/UDP and emulated IR/NFC logic. The app does not expose a complete native visit workflow. |
| Active Cover and care alerts | Sailfish cover and optional Nemo notifications. Care alerts use a tone-pattern heuristic. |
| Catch-up | The emulator processes eligible elapsed application time with an idle optimization where supported. Long gaps can still take time. |
| Callback-specific features | The app uses Qt and MCE for lifecycle and display state. Dedicated flip, outer display and LED APIs remain unconfirmed. |

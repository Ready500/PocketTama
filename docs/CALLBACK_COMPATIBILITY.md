# Callback compatibility

| Hardware or platform feature | Implementation and verification |
| --- | --- |
| 480 × 640 display | The project targets this resolution. The LCD viewport uses integer physical scaling and accounts for device pixel ratio. |
| Numeric keypad and directional pad | Defaults cover 1/2/3, star, hash, 0, arrows and OK. The UI supports simultaneous input and persistent remapping. Hardware scan codes, focus and key rollover still need testing. |
| Flip mechanism | The app uses Qt application state and MCE display state. It saves on relevant transitions and suppresses audio and LCD updates when appropriate. A Callback-specific flip API is unconfirmed. |
| Outer display and dome LEDs | A public app API is unconfirmed. The app posts care alerts through Sailfish notifications. |
| Sailfish Active Cover | The Silica cover shows the current LCD and model. Updates still need verification on a device. |
| Userspace, Qt and package installation | Check the device's userspace architecture, shipped Qt version, developer access and installation workflow before choosing an RPM target. |

[Commodore Callback](https://commodore.net/callback/) · [Jolla announcement](https://jolla.com/content/uploads/2026/06/Commodore-press.pdf) · [MCE API header](https://github.com/sailfishos/mce-dev/blob/master/include/mce/dbus-names.h) · [Sailfish Qt reference](https://docs.sailfishos.org/Reference/Qt/)

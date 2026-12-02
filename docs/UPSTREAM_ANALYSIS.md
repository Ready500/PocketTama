# Upstream-Analyse

Geprüft wurde [TamaEmu_Android 4cd580a009268d05b3002ae93f4a52918e1c50ca](https://github.com/mameise/TamaEmu_Android/tree/4cd580a009268d05b3002ae93f4a52918e1c50ca)
mit vollständiger Git-Historie und Tags. Der Android-Port nennt maragotchi als
Autor des ursprünglichen C-Kerns und nennt GPL-3.0-or-later im README. Die
mitgelieferten Urheberhinweise und CORE-CHANGES.md wurden übernommen.

| Bereich | Quellcode und Befund |
| --- | --- |
| CPU und Speicher | cpu.c/decode in cpu_step und cpu_reset, mem.c adressiert NOR/RAM/MMIO. Die Dateien sind unverändert übernommen |
| Geräte | device.c exportiert device_find, device_at und device_check. Profile ps, idl, id, id-melody, 4u (4U+), 4u-plain (4U), plus-color, plus-color-hexa |
| Boot | native-emu.c initialisiert Emu, kopiert DeviceProfile, setzt OSC3, lädt den Flash und ruft cpu_reset beziehungsweise state_load auf |
| LCD | lcd_render aus lcd.c liefert 128 × 128 Wörter im tatsächlichen Layout 0xFFRRGGBB. Der RGBA-Kommentar in emu.h spiegelt die Wortreihenfolge nicht korrekt wider |
| Firmware-Erkennung | dlc_device_of_image vergleicht bekannte Reset-Vektoren bei Offset 0x400000 oder 0, abhängig von Dump-Größe. Die Zuordnung stammt aus dlc.c |
| Eingabe | periph_buttons verwendet Bits 0–2 für A–C und setzt beim Drücken die entsprechenden Interrupt-Flags. Der fixe Mindestimpuls des Android-Adapters entfällt bei physischen Tasten |
| Timing | native-emu.c akkumuliert 1/60 s emulierte Zeit und ruft cpu_step/periph_tick bis zum Ziel auf. periph.c rechnet Taktwechsel ab und pflegt RTC/Interrupts. Der Android-Zeitausgleich erhöht rtc_mult um den Faktor 5 oder 60 |
| Audio | periph.c schreibt Tonübergänge in ToneEv. native-emu.c integriert Zyklen mit MCLK und erzeugt 16-Bit-Rechteckwellen. Androids AudioTrack wird durch Qt Multimedia ersetzt |
| Speicher | Android schreibt ein vollständiges NOR-Abbild (.sav), optional A0RAM/IVRAM/DSTRAM (.ram) und einen Snapshot (.state). state_encode schreibt nativen Emu-Speicher mit Header und Flash-CRC. Header und Payload hängen von ABI, Padding, Byteordnung, Build-ID und Layout ab |
| Save-Transfer | SettingsActivity exportiert/importiert die rohe .sav-Datei. Beim Android-Import werden .ram und .state gelöscht. Die rohe Flash-Datei lässt sich unter denselben Einschränkungen separat übertragen |
| Hintergrund und Pflege | EmuService verwendet Foreground-Service, Widget, Timer und Android-Benachrichtigungen. Die Android-Brücke erkennt eine Tonfolge als Pflegeruf und bietet firmwaregebundene Diagnose-Hooks |
| DLC | dlc.c implementiert TAMAGO-Parser, Routing und Flash-Injektion. SettingsActivity liefert Payloads, Slots, Löschen sowie Importdialoge. VDP-/NFC-Funktionen verwenden zusätzlich pn512.c und nfcpeer.c |
| Link | link.c/periph.c implementieren TCP/UDP-Transport, Auto-Link und emuliertes IR/NFC. VisitBridge und die Hauptansicht koordinieren Android-seitig. Physische Funkhardware ist für diesen Transport nicht grundsätzlich nötig |
| Build/Tests | Android Gradle/NDK und CMake bauen C plus JNI. .github/workflows/build.yml baut APKs. Im geprüften Android-Commit sind keine automatisierten Emulationstests enthalten |

Die Dateien aus core/ und dlc/ liegen bytegleich in vendor/. Die native
Anbindung lebt in src/ und verwendet weder JNI noch Android-Oberflächen. RTC
wird im nativen Catch-up mit normalen Taktraten fortgeschrieben. Damit bleiben
Timer, Firmware-Instruktionen und Interrupts in derselben Reihenfolge wie bei
kontinuierlicher Emulation. Ein beschleunigtes RTC allein gilt erst nach
Vergleichstests mit Originalfirmware als mögliche Optimierung.

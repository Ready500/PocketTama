# Funktionsvergleich

| Feature | Stand |
| --- | --- |
| Acht Geräteprofile, CPU, LCD, RTC, Flash und Eingaben | Kern bytegleich übernommen. Synthetischer iD-L-Test mit Maschinenprogramm. Spieltests aller acht Modelle offen |
| Sound | Qt PCM-Synthese aus Upstream-Tonereignissen. Reale Audioausgabe und Timing nicht vermessen |
| Bibliothek, Profile, automatische Speicherung, Wiederherstellung | Implementiert. QML-/Worker-Integrationstest mit synthetischer Firmware |
| Save-Transfer | Native Snapshots und Android-NOR-Flash (.sav) nach Modellgröße und Reset-Vektor. Android-.ram/.state bleiben offen. Flash-Transfer enthält keinen vollständigen Live-Zustand |
| DLC | Lokale Einzeldatei-Installation mit Upstream-Routing und Flash-Archiv. Slotverwaltung, Listen, Mehrfachimport und Nachweis mit echtem Payload offen |
| Besuch über TCP/UDP, emuliertes IR/NFC | C-Logik vorhanden. Native Besuchs- und NFC-Adapter, UI und End-to-End-Test fehlen |
| Active Cover und Pflegehinweis | Sailfish-Cover und optionales Nemo-Notification-Frontend. Pflegeerkennung ist eine Tonfolgen-Heuristik. Verhalten auf echter Firmware und Gerät offen |
| Zeitausgleich | Volle Emulation in kurzen Zeitbudgets. RTC-Shortcut aus Android nicht aktiviert, da Gleichwertigkeit aussteht. Bei langer Abwesenheit kann Aufholen lange dauern |
| Android-Widget, Skins und Systemdienst | Native kompakte Oberfläche und Sailfish-Cover. Keine Android-Bestandteile erforderlich |
| Callback-spezifische LED-/Außendisplay-/Klappintegration | Öffentliche, gerätespezifische Schnittstellen unbestätigt. Qt- und MCE-Fallback implementiert |

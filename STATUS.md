# Projektstatus

Version 0.1.0 wurde als Sailfish-ARM64-RPM gebaut. Die Geräteabnahme steht aus.

## Implementiert

- Nativer C-Kern und Qt-Quick-Frontend mit Worker. Alle acht Profile aus dem
  Upstream stehen zur Auswahl.
- Physische Tastenevents, Mehrfacheingaben, persistente Belegung, optionale
  Touch-Tasten sowie Pixel Perfect, Maximum Display und Clean Mode.
- Lokale Firmwarebibliothek, mehrere Profile, isolierte Spielstände,
  automatische Wiederherstellung, Sicherung und Import/Export im .tamasave-Format.
- Monotone Laufzeitmessung, persistierte UTC-Zeit, Catch-up durch normale
  Firmware-Ausführung, Qt-Multimedia-Adapter und einzelne DLC-Installation.
- Sailfish-Launcher und RPM-SPEC, Silica-Cover, MCE-Displaystatus und
  optionale Pflegebenachrichtigungen. Sailfish-spezifische Pfade sind noch
  nicht auf Sailfish ausgeführt worden.

## Ausgeführte Prüfungen

- 16 übernommene C-/Header-Dateien mit dem Upstream per SHA-256 verglichen.
- Generische Anwendung unter Windows mit Qt 5.15.2 und MinGW gebaut.
- Synthetischen C-Test unter Windows und als 32-Bit-ELF in einem lokalen Linux-Gast ausgeführt. Beide Läufe bestanden.
- Qt-/QML-Tests unter Windows ausgeführt. Die Qt-5.15-Warnungen zur
  Connections-Syntax stammen von der für Qt 5.6 beibehaltenen Schreibweise.
- GNU/Linux-ELFs des C-Tests für x86_64, x86, ARMv7 hard-float und ARM64
  erstellt. x86 wurde im Linux-Gast ausgeführt. x86_64 und beide ARM-ELFs wurden kompiliert.

## Boot-Test mit Firmwareabbildern

Am 25. November 2026 liefen neun aus der vom Nutzer gewählten Katu-Sammlung
bezogene Abbilder für alle acht Profile jeweils 600 Frames (10 emulierte
Sekunden) im nativen C-Host unter Windows. Alle lieferten ein 128 × 128
LCD-Bild ohne CPU-Stopp. Darunter waren iDLE, ein englisch gepatchtes P’s
und zwei byteverschiedene englische 4U+-Varianten. iDLE und dieses P’s-Abbild
benötigen die manuelle Modellwahl, da ihre Reset-Vektoren von den hinterlegten
Erkennungssignaturen abweichen. Die lokalen Testdateien liegen im von Git
ausgeschlossenen Verzeichnis build-firmware/.

## iDLE-Spieltest unter Qt

Der englische iDLE-Dump wurde im Qt-Desktop-Frontend geladen. Der Test
verwendete ein temporäres Profil und Qt-Tasteneingaben an das echte QML-Fenster.
Der vorhandene Spielstand lud erfolgreich. Mit A, B und C wurden das englische Essensmenü geöffnet und wieder verlassen. Im getrennten Reset-Durchlauf
wurden Uhrzeit, Geburtstag und Namensregistrierung bis zum Ei durchlaufen.
Die Wiederherstellung lieferte in beiden Durchläufen dasselbe LCD-Bild.
Der Kern erzeugte Tonübergänge. Der Nutzer bestätigte hörbaren Ton während
des Tests unter Windows. Die Audioausgabe auf Sailfish steht noch aus.

## Offene Punkte

- Sailfish SDK 3.13.5 und die VirtualBox Build Engine laufen nach Aktivierung
  von VT-x. Das Target SailfishOS-5.1.0.11-aarch64 erzeugte erfolgreich
  RPMS/harbour-tamaemu-0.1.0-1.aarch64.rpm. Der erste Build deckte einen
  inkompatiblen Qt-Aufruf bei der DLC-Installation auf. Der Aufruf wurde
  korrigiert und die Windows-Qt-Suite bestand erneut alle fünf Tests.
  Installation und Start auf Sailfish-Hardware stehen aus.
- Kein Callback für Gerätetests verfügbar. Userspace, Qt-Version,
  Entwicklerinstallation, Tastencodes, MCE-Verhalten und DPR sind offen.
- Boot-Tests mit Originalfirmware sind erfolgt. Spielbarkeit, Audiolatenz, DLC,
  Pflegeerkennung und Zeitverhalten über Tage sind mit Originalfirmware
  noch zu prüfen. Große Zeitrückstände können entsprechend lange laufen.
- Außendisplay, Dome-LED-Bindung und separates Klappsignal benötigen einen
  verifizierten Gerätevertrag. Android-.ram/.state, NFC-/Netzwerkbesuche und
  DLC-Slotverwaltung sind noch nicht portiert.
- Der nächste Integrationsschritt ist ein Sailfish-SDK-Build für das
  bestätigte Target, gefolgt vom iD-L-Firmwaretest und der Callback-Abnahme.

Siehe [Abnahme](docs/TESTING.md) und [Funktionsvergleich](docs/FEATURE_PARITY.md).

## Digital Monster Color Ver. 1

MAME 0.289 startete die Originalfirmware unter Windows bis zum Digi-Ei.
A, B und C wurden im emulierten Gerät verarbeitet. Der separate Qt-Viewer
zeigte echte LCD-Bilder aus dem MAME-Prozess und wurde als ARM64-Test-RPM
für Sailfish OS 5.1.0.11 gebaut. Der native MAME-Kern ist für ARM64 gebaut.
Die Firmware lief im SDK bis zum Digi-Ei. Neun LCD-Aufnahmen sind
pixelgleich mit dem Windows-Referenzlauf. Die Geräteabnahme steht aus. [Digimon-Testanleitung](docs/DIGIMON_COLOR.md)


## Tamagotchi P unter Windows

- In RC32 konnten verspätete Timer-Ticks während eines Minispiels das Offline-Nachholen auslösen. Der Worker unterscheidet jetzt zwischen laufender Spielzeit und Offline-Rückstand. Der Windows-Regressionscheck mit der P-Firmware deckt einen blockierten Vordergrund-Timer und echtes Nachholen nach einem Hintergrundaufenthalt ab.


## Klassische Geräte

- Gen 1, Gen 2 und Angel verwenden den direkt eingebundenen TamaLIB-Kern.
  Die Firmware-ZIPs mit LCD-Artwork bleiben das Importformat. Der Kern
  speichert neue Zustände unabhängig von alten MAME-Spielständen.
- Connection V3 gibt dritte und fünfte Piezo-Obertöne aus. Der
  Grundton und die Glättung bei Notenwechseln bleiben erhalten.

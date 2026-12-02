# TamaEMU Ultimate

TamaEMU Ultimate ist ein unabhängiges Projekt von **Ready500**.
Firmware, ROM-Archive und Spielstände werden lokal vom Nutzer bereitgestellt.
Der öffentliche Quellbaum ist ohne die optionalen Hintergrundbilder,
Faceplates und Symbolvorlagen aus dem lokalen Testbuild kompilierbar.
Lokale Designs können bei Bedarf über eine separate
`qml-local-artwork.qrc` eingebunden werden. Credits und Lizenzen stehen in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Native Qt-Quick-App für Sailfish OS mit einem S1C33-Kern für Tamagotchi und
einem MAME-Kern für Digimon. Die App verwendet lokal bereitgestellte
Firmware-Dateien und läuft offline.

| Taste | Aktion |
| --- | --- |
| 1 / 2 / 3 | A / B / C |
| * | Menü oder zurück |
| # | Tamagotchi-Anzeigemodus wechseln |
| 0 | Tamagotchi-Ton ein/aus |
| Pfeile / OK | Menü bedienen |

Die App holt beim Laden die seit dem Spielstand verstrichene Zeit nach.
Während des schnellen Vorlaufs verarbeitet die Firmware ihre Timer und
Ereignisse. Bild und Ton werden nach dem Vorlauf wieder regulär ausgegeben.
Bei MAME-Geräten ist der Öffnungszeitpunkt das feste Ziel des Vorlaufs.

Die App öffnet beim Start das zuletzt aktive V-Pet. Über **Menu → Switch V-Pet**
lässt sich ein vorhandenes Tamagotchi oder Digimon aus der gemeinsamen
Bibliothek öffnen. Unter **Menu → New V-Pet → Color Tama** das Modell oder
**Auto-detect** wählen und die Firmware-Datei öffnen. Bei einem
unbekannten Reset-Vektor lässt sich das Geräteprofil manuell auswählen. Jedes
importierte Gerät hat seinen eigenen Zustand. Einstellungen bieten eine
alternative Tastenbelegung und optionale Touch-Tasten. Im Clean Mode gelangt
man mit Stern, Zurück oder OK ins Menü.

Unter **New V-Pet → Classic Digi** oder **Color Digi** das passende Modell auswählen und das zugehörige MAME-ROM-Set
als ZIP öffnen. Die klassischen Geräte benötigen auch die LCD-SVG-Datei im ZIP.
Die internen MAME-Set-Namen lauten `digimon`, `digimonv2`, `digimonv3` und
`digicolr` für Digital Monster Color Ver. 1.

Unter **New V-Pet → Classic Tama** das Modell wählen und das vollständige
MAME-ROM-Set als ZIP importieren. Unterstützt werden Gen 1 World (Englisch,
`tama.zip`), Gen 2 Japan (`tamag2.zip`) und Angel Japan (`tamaang.zip`).
Die Sets enthalten die LCD-SVG und bei Gen 1 zusätzlich die Test-ROM.
Für diese Geräte bietet **Device Settings → Tamagotchi Background**
ausschließlich **Texture 1–4** an. Der Standard ist **Texture 3**.
Antippen des Angel-Displays löst den Vibrationssensor aus.

Für **Tamagotchi Connection V3** den gleichnamigen Eintrag unter **New V-Pet → Classic Tama**
wählen und den englischen US/EU-Dump als 512-KiB-`.bin` importieren.
Die Unterstützung umfasst LCD, Tasten, Ton und lokale Spielstände. Die
Infrarot-Verbindung zu anderen Geräten ist in der App noch nicht angebunden.
Unter **Device Settings → Connection Background** lassen sich neun Motive
mit Vorschau auswählen. **Akai** ist die Standardeinstellung.
Die 32 × 30 LCD-Punkte liegen zwischen zwei Reihen mit je fünf
Statussymbolen. Aktive Segmente erscheinen dunkler.
Unter **Device Settings → LCD Shadow** lässt sich der dezente Schatten
hinter Punkten und Symbolen für das aktive Gerät ein- oder ausschalten.

Unter **Device Settings → LCD Color** lässt sich die Farbe von Matrix und
Symbolen jedes Monochromgeräts einzeln einstellen. **Dark Gray** ist der
Standard. Zur Auswahl stehen außerdem **Black**, **Strawberry**, **Amber**
und **Mint**.

Bei Digital Monster Ver. 1 bis 3 liegen die LCD-Pixel und Symbole transparent
über dem gewählten Bild. Unter **Device Settings → Digimon Background** stehen
acht Motive mit Vorschau zur Auswahl. Die App speichert die Auswahl.
Der Standard ist **Default**. Die acht Menü- und Statussymbole
aus der LCD-Grafik bleiben im ausgeschalteten Zustand schwach sichtbar.
**LCD Shadow** ist auch für diese drei Geräte verfügbar und wird pro Gerät
gespeichert.

**App Settings** enthält die gemeinsame Tastenbelegung und **Audio Smoothing**.
Die Audiowiedergabe hat einen eigenen Ausgabetakt. Die Option **Audio Smoothing**
glättet schnelle Audioübergänge und vergrößert bei Tamagotchi den Puffer.
Sie ist standardmäßig aus. **Device Settings**
speichert die Anzeige, **Mute** und **Volume** für das aktive V-Pet.
**Test Sound** prüft die Digimon-Tonausgabe mit einem kurzen Testton.
**Save** speichert das aktive Tamagotchi oder Digimon, einschließlich Digital
Monster Color. Color speichert auch beim regulären Beenden. **Reset Device**
startet das Gerät mit einem frischen Zustand, **Erase Device** entfernt den
Eintrag samt lokaler Firmware und Spielstand aus der Bibliothek.

**Quit** beendet die Windows-App. Auf Sailfish kehrt **Quit** zur Startansicht
zurück. Ein laufendes V-Pet bleibt bei aktivierter Hintergrundemulation aktiv.
Die Oberfläche der App ist auf Englisch. Tamagotchi holt verstrichene Zeit
bei aktivierter Option **Catch Up Time** nach.

RC 22 ist ein ARM64-RPM für das SDK-Ziel Sailfish OS 5.1.0.11. Nach dem
Kopieren auf das Gerät kann das Paket im Entwicklermodus installiert werden:

```sh
devel-su pkcon install-local /pfad/zu/harbour-tamaemu-0.2.0-0.22.rc22.aarch64.rpm
```

Alle vier Digimon-Modelle wurden im ARM64-SDK gestartet und auf LCD-Ausgabe
geprüft. Ein Test auf dem physischen Callback steht aus. Die Tonhöhe für
Digital Monster Color ist geschätzt. Pendulum Color und Tamagotchi Pix
sind außerhalb des Funktionsumfangs dieses Release Candidate.

[Build und Installation](docs/BUILD.md) · [Arbeitsstand](STATUS.md) ·
[Callback-Kompatibilität](docs/CALLBACK_COMPATIBILITY.md)

Der Emulator stammt von maragotchi und der Android-Port von mameise.
Der Quellcode steht unter GPL-3.0-or-later. Dies ist ein unabhängiges Projekt.
Firmware gehört nicht zum Lieferumfang.



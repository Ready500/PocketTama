# Digital Monster Color Ver. 1

## Reproduzierbarer Referenztest

MAME 0.289 für Windows, Maschine digicolr, mit internem ROM
internal_rom_221017a.bin (64 KiB) und dmc_v1_base.bin (8 MiB SPI-Flash).
Beide SHA-1-Werte stimmen mit dem MAME-Treiber überein. MAME -verifyroms
meldete das Set als gültig. Lokale ROM-Dateien liegen unter build-digimon/
und werden von Git ignoriert.

Den Test aus einem separaten Arbeitsordner ausführen. roms enthält das Set
digicolr.zip. Der Pfad zum Lua-Skript kann absolut angegeben werden.

```sh
mame -verifyroms digicolr -rompath roms
mame digicolr -rompath roms -noreadconfig -video none -sound none -nothrottle -seconds_to_run 12 -autoboot_delay 0 -autoboot_script /pfad/tests/digicolr-mame-probe.lua -snapshot_directory snap
```

Der Test liest den sichtbaren 96 × 96 Pixel großen LCD-Bereich aus und
drückt die drei Eingabefelder am emulierten PORTA.
Die Aufnahmen wurden überprüft.

| Bild | Befund |
| --- | --- |
| 60 | Startlogo |
| 120 | C öffnet die Uhrzeiteinstellung, 0:00 |
| 200 | A ändert die Stunde auf 1:00 |
| 260 | B ändert die Minute auf 1:01 |
| 320 | C bestätigt, Digi-Ei sichtbar |
| 480 | Digi-Ei, weitere Animationsänderung |

MAME beendete den zwölf emulierte Sekunden langen Lauf mit Exitcode 0.
Windows meldete Warnungen zur XInput-Erkennung. Die Testeingaben gingen
direkt an MAMEs Eingabefelder und wurden sichtbar verarbeitet.

## Nativer Qt-Viewer

Der experimentelle Viewer in backends/digicolr ist unabhängig von der
Tamagotchi-App. Er startet ein separat bereitgestelltes MAME mit digicolr,
zeigt den 96 × 96 großen LCD-Framebuffer mit ganzzahliger Skalierung und
übersetzt 1/2/3 in A/B/C. Der Viewer benötigt MAME 0.289 oder einen kompatiblen
nativen MAME-Build sowie einen lokalen Ordner mit digicolr.zip.

```sh
digicolr-viewer /absoluter/pfad/zu/mame /absoluter/pfad/zu/roms
```

Mit --probe 2 läuft der Viewer ohne sichtbares Fenster und beendet sich nach zwei unterschiedlichen LCD-Bildern.
Der Windows-Viewer zeichnet das LCD standardmäßig mit einem OpenGL-Widget
und fordert Doppelpufferung mit Swap-Intervall 1 an. Windows-Treiber können
diese Anforderung ignorieren. Mit --software steht der QWidget-Renderer
auch direkt zur Verfügung. --probe-vsync prüft die Präsentation mindestens
eines LCD-Bilds durch OpenGL. Der Probe-Modus prüft
unter Windows zusätzlich die vom Widget gezeichneten RGB-Pixel gegen die
beiden von MAME empfangenen Bilder. Der Windows-Plattformtest war erfolgreich.
Im Sailfish-ARM64-SDK lieferte der neue ARM64-Kern ebenfalls beide Bilder.
Der Viewer beendete den Test mit Exitcode 0 und fuhr MAME über die Pipe herunter.
Die sichtbare Qt-Oberfläche auf dem Callback muss am Gerät geprüft werden.
Der separate Protokolltest lieferte 180 Nachrichtenwechsel und 13 verschiedene
LCD-Bilder mit der Testsequenz C/A/B/C. Der ARM64-Viewer wurde mit sfdk für
SailfishOS-5.1.0.11 gebaut. Sein Test-RPM enthält den Viewer und das eingebettete
Lua-Skript. MAME und ROM-Abbilder werden separat bereitgestellt.

## Horizontale Bildrisse

MAMEs Screen-Bitmaps können sowohl bereits aktualisierte als auch noch
alte LCD-Zeilen enthalten. Der Viewer liest deshalb den 96 × 96 Pixel
großen RGB565-Ausschnitt direkt aus dem emulierten ST7735. Ein Lua-Timer
prüft jede emulierte Millisekunde, ob sich Kommando oder Schreibposition
ändern. Nach drei unveränderten Abtastungen steht der RAM-Inhalt für den
nächsten 60-Hz-Tick bereit. Schlafmodus und Display aus ergeben Schwarz.
Die frühere Wartezeit auf zwei identische 60-Hz-Bilder entfällt.

Ein Windows-Test über 1260 emulierte Bildintervalle umfasste Start, Uhr
und Menü. Keines der 37 ausgegebenen Bilder entsprach pixelgenau einem
der 17 als Mischbilder erkannten MAME-Rohbilder. 46 PWM-Tonimpulse
kamen über das Protokoll an. MAME endete regulär.

Unter Windows wartet MAME nicht mehr auf eine Antwort des Viewers pro
Tick. Der Viewer veröffentlicht Änderungen der Tastenmaske atomar im
temporären Arbeitsverzeichnis. Die Lua-Seite liest den letzten Zustand
pro Tick. Im Test mit 250 ms künstlicher Pause beim Lesen der Ausgabe
waren die nächsten acht Ticks gepuffert. Im synchronen Modus benötigten
sie nach Ende der Pause weitere 151 ms.

Der LCD-Datenstrom überträgt RGB565. Nach einer vollständigen Aufnahme
enthält die Ausgabe nur noch veränderte Zeilen. Im Vergleichstest über 720
Ticks sank der LCD-Datenstrom von 1.481.200 auf 289.450 Byte. Alle 20
Bildänderungen waren zum selben Tick pixelgleich. 33 Tonimpulse blieben
erhalten.

Beim Wechsel zwischen Digimon-Ansicht und Uhr läuft MAME unter Windows
mit Echtzeitbegrenzung und deaktiviertem Leerlaufschlaf. In zwei
Vergleichsläufen betrug die längste Taktlücke 45,6 und 34,9 ms mit
Leerlaufschlaf sowie 23,6 und 26,1 ms ohne. Das kann die CPU-Last
erhöhen. Während der getesteten Scrollphase kam typischerweise alle
zwei Emulationstakte ein geändertes LCD-Bild an.

## Emulationstakt prüfen

Normalbetrieb läuft mit MAMEs Echtzeitbegrenzung, Zielgeschwindigkeit 1,0,
deaktiviertem automatischem Frameskip und deaktivierter Anpassung an
die Monitorfrequenz. Der Taktbericht misst jeweils 300 Emulationstakte
gegen die monotone Host-Zeit von MAME. Über --timing-report erscheinen
die gemessene Geschwindigkeit und der längste Taktabstand. Im normalen
Start werden Geschwindigkeiten außerhalb 98–102 % gemeldet.

Die zwei ersten Messfenster des Windows-OpenGL-Tests ergaben 91,97 %
und 94,04 % Echtzeit. Diese Werte zeigen die verbleibende Abweichung
auf dem Testsystem. Der MAME-Treiber setzt das LCD auf 60 Hz und den
emulierten GPCE4 auf 96 MHz als Näherung. Die Generalplus-Unterlagen
nennen für die dokumentierte GPCE4XXXX-Reihe bis zu 48 MHz. Außerdem
verwendet der Treiber feste Näherungen für Timer A, Timer C und SPI2.
Ein Abgleich der CPU- und Peripherietakte mit dem Original fehlt.

## PWM-Summer unter Windows

Die Firmware schreibt bei C, A und B den Timer-B-Reload e845 und aktiviert
PWM0 mit 02ff. Nach etwa 82,5 ms setzt sie PWM0 auf null. Der Viewer liest
diese Registerwechsel über MAME-Lua und gibt Dauer und geschätzte Tonhöhe
über WinMM wieder. Die 24-MHz-Timerbasis ist eine Annahme. Die daraus
berechneten rund 3,95 kHz und die sinusförmige Wiedergabe sind am Original
noch nicht akustisch abgeglichen.

Der Windows-Test mit --probe 2 --probe-audio löste C in der emulierten
Firmware aus. WinMM akzeptierte den Puls mit 82498 µs und Reload e845.
Die Wiedergabe beginnt, sobald die Firmware den PWM-Puls beendet hat.
Diese Ausgabe ist auf Windows beschränkt.

## Schnellerer GPCE4-Kern

Für den Teilbuild von MAME 0.289 liegen die Patches unter
`backends/digicolr`. `mame-gpce4-irq-levels.patch` meldet Änderungen an
Interrupt-Leitungen nur bei einem Pegelwechsel. `mame-unsp-cached-fetch.patch`
nutzt den vorhandenen MAME-Adresscache beim Befehlsabruf. Beide Patches
gelten für Windows und ARM64. Für den Windows-Build mit MSYS2 UCRT64
ergänzt `mame-windows-ucrt-audio-guids.patch` die Audiosymbole beim Linken.

## Schlafzeit nachholen

Der Digimon-Color-Schlafsprung ist auf das verifizierte englische
Ver.1-Archiv und ein geprüftes Schlafstadium beschränkt. Die Firmware
berechnet den nächsten Zustandswechsel und die nachfolgende Wachzeit.
Fehlt die Bestätigung des Kerns, wiederholt die App das Nachholen ab
dem bisherigen Spielstand mit dem regulären Verfahren.

Für einen Windows-Kern der Reihe nach
`mame-unsp-cached-fetch.patch`, `mame-gpce4-irq-levels.patch`,
`mame-gpce4-catchup.patch`, `mame-gpce4-catchup-timer-a.patch` und
`mame-gpce4-sleep-replay.patch` anwenden. Das Skript
`backends/digicolr/build-sailfish-mame.sh` wendet diese Patches für
ARM64 an.
## ARM64-Kern kompilieren

Der Teilbuild verwendet MAME 0.289, Commit f34f02505e32c1993c6a782b6814232cbfc74e36,
im Sailfish-SDK-Target SailfishOS-5.1.0.11-aarch64. Als Build-Abhängigkeiten
benötigt der SDL-Ausgabepfad SDL2-devel und SDL2_ttf-devel. Fontconfig und
EGL stammen aus dem SDK-Target. Bei MAME 0.289 setzt der lokale Build
im NO_X11-Zweig von scripts/src/3rdparty.lua zusätzlich WL_EGL_PLATFORM=1
für BGFX. Damit verwendet der mitgelieferte EGL-Header Wayland-Typen.
Der Make-Aufruf im SDK-Build-Shell lautet

```sh
make -j2 linux SUBTARGET=digicolr \
  SOURCES=src/mame/handheld/generalplus_gpce4.cpp \
  OSD=sdl TARGETOS=linux ARCHITECTURE= PLATFORM=arm64 PTR64=1 LAYOUTS= \
  NO_X11=1 NO_USE_XINPUT=1 NO_OPENGL=1 NO_USE_MIDI=1 NO_USE_PORTAUDIO=1 \
  NO_USE_PULSEAUDIO=1 NO_USE_PIPEWIRE=1 USE_QTDEBUG=0 USE_PCAP=0 USE_TAPTUN=0 \
  SYMBOLS=0 OPTIMIZE=1 NOWERROR=1
```

Auf Windows beschleunigt ein lokaler Quellordner in der SDK-VM die
Kompilierung. Die Makefiles erwarten einen regulären relativen Buildordner.
Die ältere 32-Bit-SDK-VM stellt auf diesem Rechner trotz größerer
Speicherzuweisung rund 3,5 GiB RAM bereit. Bei vier parallelen Compiler-Jobs
war die VM vorübergehend über SSH nicht erreichbar. Der Build wurde mit zwei
Jobs aus dem vorhandenen Buildordner fortgesetzt.
Für luaengine.cpp wurden GCCs Optimierung auf O0 und die Speicherbereinigung
auf ggc-min-expand=5 und ggc-min-heapsize=32768 gesetzt. Diese Parameter
gelten allein für dieses Modul. In der Build Engine wurde vorübergehend
`#pragma GCC optimize("O0")` am Anfang von luaengine.cpp gesetzt. GNU Make
liest die folgende Zeile aus einer Datei, die über MAKEFILES eingebunden
wird.

```make
obj/Release/src/frontend/mame/luaengine.o: private override ALL_CXXFLAGS += --param=ggc-min-expand=5 --param=ggc-min-heapsize=32768
```

## ARM64-Firmwaretest

Der SDK-Build erzeugte build-digimon/digicolr-mame-aarch64. Die Datei ist
ein dynamisch gelinktes AArch64-Linux-ELF für Sailfish OS 5.1.0.11.
Der Test innerhalb des ARM64-SDK-Targets lief mit dem QEMU-User-Mode des
SDK. MAME validierte beide ROMs und beendete den Zwölf-Sekunden-Test mit
Exitcode 0. Alle neun 96 × 96 großen LCD-Aufnahmen sind pixelgleich mit
dem Windows-Referenzlauf. C öffnete die Uhr, A und B stellten 1:01 ein
und C bestätigte bis zum Digi-Ei.

Das ELF benötigt unter anderem SDL2, SDL2_ttf, EGL, Fontconfig und
FreeType. SHA-256 der getesteten Datei

```text
d0c84b68a520a37209c52f36b388dc05eb7e612c112a380392a961fe9864033e
```

## Stand des Emulations-Backends

Der bestehende Sailfish-Port enthält weiterhin das Epson-S1C33-Backend.
Der Digimon-Viewer nutzt einen separaten Prozess. Er reicht über eine lokale
Pipe A/B/C als Bitmaske an das Skript und erhält unveränderte Bildschirmzustände
als kurze Lebenszeichen. Der ARM64-SDK-Test bestätigte die Verbindung zum nativen
MAME-Build mit GPCE4-Unterstützung. Ton, längerer Spielbetrieb,
Speicherung, Verbindungen und Pendulum Color sind offen. MAME führt den
Treiber weiterhin als MACHINE_NOT_WORKING und MACHINE_NO_SOUND.

Quellen: [MAME-Treiber 0.289](https://github.com/mamedev/mame/blob/mame0289/src/mame/handheld/generalplus_gpce4.cpp),
[MAME 0.289](https://github.com/mamedev/mame/releases/tag/mame0289),
[MAME-Lua-Eingabe](https://docs.mamedev.org/luascript/ref-input.html).



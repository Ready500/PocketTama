# Klassisches Digital Monster

Der Windows-Testbuild startet die japanischen Originalversionen
Digital Monster Ver. 1 von 1997 sowie Ver. 2 und Ver. 3 von 1998.
MAME 0.289 emuliert den Epson E0C6S48 und zeichnet die LCD-Segmente
über das zugehörige SVG. Der Treiber führt die externe Verbindung als
unemuliert.
[MAME-Treiber](https://github.com/mamedev/mame/blob/mame0289/src/mame/handheld/hh_e0c6200.cpp)

## Windows-Test

Im Ordner build-digimon/Digimon-Classic-Windows-x64 startet
Digimon Classic starten.cmd die gewählte Version. Das lokale ROM-Verzeichnis
enthält digimon.zip, digimonv2.zip und digimonv3.zip. Alle drei Archive
bestanden MAMEs ROM-Prüfung. Das portable ZIP enthält Starter und MAME.

A, B und C liegen standardmäßig auf linker Strg-Taste, linker Alt-Taste
und Leertaste. Tab öffnet das MAME-Menü zur Konfiguration der Eingabe.
Beim regulären Beenden verwendet MAME einen automatischen Spielstand pro
Version.
[MAME-Tastaturbelegung](https://docs.mamedev.org/usingmame/defaultkeys.html)

Der Lua-Test in tests/digimon-classic-probe.lua erzeugte bei jedem Modell
zehn aktive LCD-Zustände. Die aufgezeichnete emulierte Audioausgabe enthielt
bei allen drei Versionen Signalwechsel. Die Aufnahmen reichen bis zum
Digi-Ei. Die native Sailfish-Version dieser Geräte steht noch aus. Ihr
MAME-Teilbuild benötigt hh_e0c6200.cpp und die SVG-LCD-Ausgabe.


## Englische LCD-Beschriftungen

TamaEmu lädt die geprüften japanischen Original-ROMs für Ver. 1–3 und
ersetzt beim Start die Bilddaten für die Einheiten und die Beschriftungen
der Status-, Futter- und Lichtmenüs im Arbeitsspeicher. Die Dateien und
Spielstände bleiben mit den Original-ROMs kompatibel. Der Patch prüft die
ROM-Größe und CRC32. Abweichende ROM-Versionen starten mit ihrer eigenen
Darstellung.

Die Bitmuster der Texte liegen in den Operanden von LBPX- und RETD-Befehlen.
[Analyse des Grafikformats](https://github.com/willmcginnis/digimon-vpet-1997-disassembly/blob/main/article/README.md#sprites-are-code)

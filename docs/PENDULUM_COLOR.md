# Digimon Pendulum Color

Der Port ist vorerst eingestellt. Die erneute Suche nach einem
verifizierbaren Nature-Spirits-Firmwarepaar ergab keine Bezugsquelle.
Der Starttest und die Registerspur bleiben für spätere Abzüge nutzbar.

Erstes Ziel ist **Ver. 1 Nature Spirits**. Die lokale Maschinenliste von
MAME und der GPCE4-Treiber führen Digital Monster Color als digicolr.
Für Pendulum Color wurde darin kein Geräteeintrag gefunden.
[MAME-GPCE4-Treiber](https://github.com/mamedev/mame/blob/master/src/mame/handheld/generalplus_gpce4.cpp)

Eine öffentliche Geräteuntersuchung nennt einen GPCE4064B, einen
MX25L6433F-SPI-Flash, ein ST7735SV-LCD und einen Piezo-Schallwandler.
Sie berichtet auch von einer Auslesung des internen MCU-ROMs. Für den
lokalen Starttest fehlen ein passendes internes ROM und ein passender
SPI-Flash-Abzug desselben Modells. Der GPCE4-Kern und die LCD-Ausgabe
sind deshalb Kandidaten für die Portierung.
[Untersuchung der Pendulum-Color-Platine](https://www.reddit.com/r/MAME/comments/1smphcg/about_creating_emulator_of_my_own_based_on_mame/) ·
[GPCE4-Refactoring in MAME](https://github.com/mamedev/mame/pull/15246)

## Firmware aufnehmen

Der schreibgeschützte Prüflauf erwartet einen rohen 8-MiB-SPI-Flash-Abzug.
Er vergleicht drei dokumentierte SHA-256-Prüfsummen für Nature Spirits. Bei
einem abweichenden Codebereich bricht der Test ab. Abweichende Grafik- oder
Endbereiche werden gemeldet. Ein optionales MCU-ROM wird als separate Datei
mit Größe und SHA-256 erfasst. Dafür fehlt eine verifizierte Referenz.
[DmcHashCheck-Referenzdaten](https://github.com/GMMan/DmcHashCheck/blob/master/DmcHashCheck/HashChecker.cs)

```powershell
.\tests\penc1-firmware-check.ps1 -Flash .\build-digimon\penc1-flash.bin -McuRom .\build-digimon\penc1-mcu.bin
```

## Erster GPCE4-Startversuch

```powershell
.\tests\gpce4-boot-probe.ps1 -Mame .\.tooling\mame\mame.exe -Flash .\build-digimon\penc1-flash.bin -McuRom .\build-digimon\penc1-mcu.bin
```

Der Test verwendet vorläufig das Gerätemodell digicolr mit den lokalen
Abzügen. Die Kopien, das Protokoll und die LCD-Aufnahmen entstehen in
einem eigenen Laufordner unter build-digimon. MAMEs digicolr-Prüfsummen
beziehen sich auf Digital Monster Color. Bei einem Pendulum-Abzug sind
abweichende Prüfsummen für diese provisorische Zuordnung zu erwarten.
Die Testzuordnung nimmt für das MCU-ROM die 64 KiB des vorhandenen
MAME-Geräts an. Ein Pendulum-Abzug mit anderer Größe braucht eine
entsprechende ROM-Zuordnung.

Der Kontrolllauf mit dem verifizierten Digital-Monster-Color-Firmwarepaar
erzeugte innerhalb von zwölf emulierten Sekunden sechs veränderte,
nicht einfarbige LCD-Aufnahmen. MAME beendete den Lauf mit Exitcode 0.
Für den Pendulum-Startversuch fehlen die Abzüge.

Mit `-Trace` erfasst derselbe Starttest zusätzlich GPIO- und SPI2-Zugriffe
sowie Takt-, Timer-, PWM- und DAC-Register. Er protokolliert Zeitstempel für
die ersten Wertewechsel und zählt alle Zugriffe. Beim Digital-Monster-Color-
Kontrolllauf wurden unter anderem 1.500 Lesezugriffe auf Port A und jeweils
341.533 SPI2-Sende- und Empfangszugriffe erfasst. Der LCD-Test lief auch mit
aktivierter Spur vollständig durch. Die Zuordnung des Bewegungssensors
kann erst mit einem Pendulum-Firmwarelauf oder einer Platinenmessung
überprüft werden.

## Kriterien für den ersten spielbaren Build

1. Die Originalfirmware startet nativ im GPCE4-Treiber und erreicht die Uhr.
2. A, B und C werden an den vom Gerät gelesenen Eingängen verarbeitet.
3. Windows simuliert eine Bewegung über eine Taste. Der Callback liefert
   Bewegungsdaten über seinen Beschleunigungssensor, sobald der Zugriff
   darauf geprüft wurde. Die emulierte Firmware zählt die Bewegungen im
   Training und im Kampf.
4. LCD, Ton und Taktverhalten werden mit dem Originalgerät abgeglichen.

Bandai beschreibt das Schütteln als Eingabe für Training und Kampf. Die
Sensoranbindung ist eine zusätzliche Aufgabe zum bisherigen DMC-Viewer.
[Bandai-Anleitung für Pendulum Color 1–3](https://www.p-bandai.com/us/contents/div/2030/images/Digimon%20Pendulum%20Color_Web%20manual_EN%20%281%29.pdf)

Foxol führt Pendulum Color bereits als unterstützte Gerätefamilie. Die
Ankündigung nennt eine spätere Veröffentlichung des Kerns. Bei der Suche
wurde kein öffentliches Repository für diesen Kern gefunden.
[Foxol-Versionshinweise](https://apps.apple.com/us/app/foxol/id6757157265) ·
[Ankündigung des Entwicklers](https://www.reddit.com/r/digimon/comments/1w63v8a/i_made_a_dm_dmc_and_penc_emulator/)

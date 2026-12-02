# Tests und Abnahme

## Tests ausführen

In zwei separaten Build-Ordnern jeweils das angegebene qmake-Projekt öffnen.

| Projekt | Aufruf nach qmake und make | Abdeckung |
| --- | --- | --- |
| tests/core-smoke.pro | ./core-smoke | Synthetisches S1C33-Programm, ungültiger Dump, iD-L-Bootvektor, CPU-Zeit, Tastenkombination, LCD-Farben, Zustand und Formatfehler |
| tests/qt-smoke.pro | QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software ./qt-smoke | Echter Worker mit synthetischem ROM, QML-Menü, Tastendruck und Loslassen, 384 × 384 bei DPR 1, 480 × 480 in Maximum Display, ganzzahlige Skalierung bei DPR 1,25, Profile, Backups, Format-Integrität, Export und Reimport |

Der Zeittest prüft gespeicherte UTC-Intervalle von 10 min, 1 h, 8 h, 24 h
und 3 Tagen, zurückgestellte Systemuhr, UTC-Offset und das 30-Tage-Limit
über deterministische Testwerte. Das ist ein Test der Zeitreferenz. Er
ersetzt keine mehrtägige Ausführung der Originalfirmware.

## Optionaler iDLE-Test mit eigener Firmware

Im bereits gebauten Qt-Test unter Windows oder Linux den Testfall realFirmware
aufrufen. TAMA_TEST_ROM zeigt auf den englischen iDLE-Dump. TAMA_TEST_OUTPUT
ist ein bestehender Ordner für nummerierte LCD-Aufnahmen. TAMA_TEST_KEYS
enthält die Qt-Tastensequenz (1 = A, 2 = B, 3 = C, Punkt = zwei Sekunden
warten). Der Test importiert das Abbild über den regulären Controller, gibt
die Tasten an das QML-Fenster und vergleicht das Bild nach einem Neustart des
Controllers mit dem gespeicherten Bild. Die Firmware und Spielstände werden
in einem temporären Testprofil verarbeitet.

Mit 1212.222222222222222.11123 wurde beim ausgewählten iDLE-Dump der
Reset bestätigt, die Uhrzeit und das Geburtsdatum übernommen, ein Name
registriert und die Ansicht mit dem Ei erreicht. Die Aufnahmen wurden
visuell kontrolliert. Mit 2.1123 wurde der vorhandene Spielstand geöffnet, das englische Menü FRIDGE / MEAL / SNACK angezeigt und wieder verlassen. Soundereignisse wurden zusätzlich im C-Kern nachgewiesen.
Die akustische Ausgabe und Latenz wurden nicht gemessen.
## Offene Abnahme

- Englisches iD-L-ROM vom Benutzer importieren. Boot, A/B/C, Menüs,
  Ton, Pflegeruf, Persistenz und Spielfortschritt gegen den Android-Port
  prüfen. Die restlichen Geräte mit eigener Firmware prüfen.
- Kontinuierliche Referenzläufe gegen Suspend und Catch-up vergleichen.
  Bei 10 min, 1 h, 8 h, 24 h und mehreren Tagen RTC, Bedürfnisse,
  Alter und Ereignisse aus der Originalfirmware vergleichen.
- Im Sailfish SDK das RPM bauen, installieren, aus dem Launcher starten
  und wieder deinstallieren. Aktives Cover, Sailjail-Zugriff,
  Benachrichtigung und Audiogerät erfassen.
- Am Callback tatsächliche Pixelgröße/DPR, Scan-Codes, gehaltene und
  gleichzeitige Tasten, Klappwechsel und Suspend prüfen. CPU, Arbeitsspeicher,
  Emulationsgeschwindigkeit, LCD-Aktualisierungen, Audio-Underruns und
  Energieverbrauch protokollieren.
- Bei längeren Läufen harte Beendigung während des Speicherns, viele
  Profilwechsel, stabilen Audiopuffer und Echtzeit-Catch-up erfassen.



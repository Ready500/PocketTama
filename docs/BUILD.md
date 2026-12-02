# Bauen und installieren

## Allgemeiner Qt-5-Build

Benötigt werden Qt Core, Gui, Quick, QML, Multimedia, qmake, ein C11- und ein C++14-Compiler.
Qt Test kommt für den Integrationstest hinzu. Im Quellordner oder in einem separaten
Build-Ordner die .pro-Datei an qmake übergeben.

```sh
qmake /pfad/zu/TamaEmu_Sailfish/harbour-tamaemu.pro CONFIG+=release
make -j4
./harbour-tamaemu
```

Unter Windows mit Qt-MinGW wird mingw32-make statt make verwendet. Qt- und
Compiler-bin-Verzeichnisse müssen zum verwendeten Qt-Build passen.

## Sailfish OS

Das [Sailfish SDK](https://docs.sailfishos.org/Tools/Sailfish_SDK/Installation/)
mit Build Engine und nutzbarem VM-Backend installieren. In Qt Creator oder
mit sfdk ein offizielles Target für die Geräte-Userspace-Architektur und OS-Version
wählen. Auf dem Callback zunächst rpm --eval '%{_arch}' und /etc/os-release
prüfen, sofern der Hersteller regulären Entwicklerzugang bereitstellt.

```sh
sfdk tools list
sfdk -c target=<installiertes-target> build
```

Das SPEC unter rpm/ aktiviert den Sailfish-Build mit CONFIG+=sailfish. Ein
erfolgreicher SDK-Build legt das RPM in RPMS/ ab. Ein SDK-Emulator benötigt
das dazugehörige Target und dessen Architektur. In Qt Creator lässt sich das
Paket über das konfigurierte Emulator-Gerät installieren und starten. Die
[offiziellen SDK-Schritte](https://docs.sailfishos.org/Tools/Sailfish_SDK/Building_packages/)
beschreiben alternativ die CLI.

Für echte Hardware das passende RPM über den offiziellen Datei-/Paketmanager
oder die vom Gerät bereitgestellte Entwicklerinstallation installieren. Ob die
angepasste Callback-Distribution die normale Installation zulässt, ist
offen. Das Paket installiert Binary, Desktop-Eintrag und Launcher-Icon.
Nutzerdaten im privaten QStandardPaths-AppDataLocation bleiben bei einer
regulären Paketentfernung bestehen.

Bei Startproblemen zunächst den SDK-Run-Log oder den Systemjournal-Eintrag
prüfen. Die Einstellung **Tastencodes protokollieren** schreibt empfangene
Qt-Keycodes, Scan- und Virtual-Codes ins Qt-Log.


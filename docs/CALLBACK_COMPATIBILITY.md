# Callback-Kompatibilität

| Eigenschaft | Integration und Abnahme |
| --- | --- |
| 480 × 640 | Vorgabe des Projektauftrags. Der native LCD-Viewport verwendet ganzzahlige physische Skalierung und berechnet X/Y aus DPR |
| Numerischer Tastenblock und Steuerkreuz | Qt-Tasten 1/2/3, Stern, Raute, 0, Pfeile und OK sind vorbelegt. UI akzeptiert Mehrfacheingaben und persistente Neubelegung. Echter Keycode, Fokus und Rollover sind offen |
| Klappmechanismus | Kein öffentlich dokumentierter Callback-spezifischer Vertrag gefunden. Anwendung nutzt Qt-Status und MCE-Displaystatus, speichert beim Übergang und stoppt Audio. Display aus deaktiviert die LCD-Publikation |
| Außendisplay und Dome-LEDs | Commodore beschreibt Systemfunktionen. Eine öffentliche App-API ist unbestätigt. Pflegehinweise gehen an Sailfish-Benachrichtigungen. Eine eventuelle Ausgabe auf Hardware bestimmt die Firmware |
| Sailfish Active Cover | Silica-Cover mit aktuellem LCD und Modell. Ausführung und Aktualisierung auf Sailfish offen |
| Userspace, Qt und Paketinstallation | ARM-CPU-Angabe reicht zur Festlegung des RPM-Targets nicht. Userspace, ausgelieferte Qt-Version, Entwicklerzugang und Installationsweg sind auf dem Gerät zu erfassen |

Quellen: [Commodore Callback](https://commodore.net/callback/),
[Jolla-Pressemitteilung](https://jolla.com/content/uploads/2026/06/Commodore-press.pdf),
[MCE-API-Header](https://github.com/sailfishos/mce-dev/blob/master/include/mce/dbus-names.h),
[Sailfish Qt-Referenz](https://docs.sailfishos.org/Reference/Qt/).

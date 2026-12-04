TEMPLATE = app
TARGET = harbour-tamaemu
QT += quick multimedia svg xml
CONFIG += c++14
CONFIG -= app_bundle
QMAKE_CFLAGS += -std=gnu11 -fno-strict-aliasing
DEFINES += LINK_LEAD_US=1500
INCLUDEPATH += vendor/core vendor/dlc
SOURCES += src/main.cpp src/controller.cpp src/worker.cpp src/storage.cpp src/session.c src/digimon.cpp
HEADERS += src/controller.h src/worker.h src/storage.h src/session.h src/jobs.h src/digimon.h src/audiosmoothing.h backends/digicolr/lcdprotocol.h
RESOURCES += qml.qrc
exists(qml-local-artwork.qrc): RESOURCES += qml-local-artwork.qrc

include(core.pri)

contains(CONFIG, sailfish) {
    CONFIG += link_pkgconfig
    PKGCONFIG += sailfishapp
    DEFINES += TAMA_SAILFISH
    target.path = /usr/bin
    desktop.files = harbour-tamaemu.desktop
    desktop.path = /usr/share/applications
    icon.files = icons/86x86/harbour-tamaemu.png
    icon.path = /usr/share/icons/hicolor/86x86/apps
    INSTALLS += target desktop icon
}

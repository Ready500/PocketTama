TEMPLATE = app
TARGET = harbour-tamaemu
QT += quick multimedia svg xml
CONFIG += c++14
win32:CONFIG += resources_big
CONFIG -= app_bundle
QMAKE_CFLAGS += -std=gnu11 -fno-strict-aliasing
DEFINES += LINK_LEAD_US=1500
INCLUDEPATH += vendor/core vendor/dlc
SOURCES += src/main.cpp src/controller.cpp src/worker.cpp src/storage.cpp src/session.c src/digimon.cpp
HEADERS += src/controller.h src/worker.h src/storage.h src/session.h src/jobs.h src/digimon.h src/audiosmoothing.h src/uifont.h
SOURCES += src/pixdevice.cpp src/pixcamera.cpp
HEADERS += src/pixdevice.h src/pixcamera.h src/pixaudioqueue.h src/emulationspeed.h
RESOURCES += qml.qrc
!contains(CONFIG, sailfish):exists(qml-local-artwork.qrc): RESOURCES += qml-local-artwork.qrc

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
    pixworker.files = $$files($$PWD/backends/tamagotchi-pix/*.py)
    pixworker.path = /usr/share/harbour-tamaemu/pix
    pixgate.target = pix_instruction_gate.so
    pixgateSource = $$PWD/backends/tamagotchi-pix/instruction_gate.c
    pixgate.depends = $$pixgateSource $$files($$PWD/backends/tamagotchi-pix/pix_*.h)
    pixgate.commands = $(CC) -O3 -ffp-contract=off -fPIC -shared -o $$shell_quote($$pixgate.target) $$shell_quote($$pixgateSource) -lm
    QMAKE_EXTRA_TARGETS += pixgate
    POST_TARGETDEPS += $$pixgate.target
    pixgateInstall.files = $$OUT_PWD/pix_instruction_gate.so
    pixgateInstall.path = $$pixworker.path
    pixgateInstall.CONFIG += no_check_exist
    INSTALLS += target desktop icon pixworker pixgateInstall
}

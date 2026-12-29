TEMPLATE = app
TARGET = qt-smoke
QT += quick multimedia svg xml testlib
CONFIG += c++14 console
CONFIG -= app_bundle
QMAKE_CFLAGS += -std=gnu11 -fno-strict-aliasing
DEFINES += LINK_LEAD_US=1500
INCLUDEPATH += ../src ../vendor/dlc
SOURCES += qt_smoke.cpp ../src/controller.cpp ../src/storage.cpp ../src/worker.cpp ../src/session.c ../src/digimon.cpp
HEADERS += ../src/controller.h ../src/worker.h ../src/digimon.h ../src/audiosmoothing.h
RESOURCES += ../qml.qrc
exists(../qml-local-artwork.qrc): RESOURCES += ../qml-local-artwork.qrc
include(../core.pri)

SOURCES += ../src/pixdevice.cpp ../src/pixcamera.cpp
HEADERS += ../src/pixdevice.h ../src/pixcamera.h

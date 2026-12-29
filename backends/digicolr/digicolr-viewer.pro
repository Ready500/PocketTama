win32: QT += widgets
else: QT += quick
CONFIG += c++14
CONFIG -= app_bundle
TARGET = digicolr-viewer
SOURCES += main.cpp
HEADERS += buttoninput.h
include(gpce4.pri)
contains(CONFIG, native_only) {
    DEFINES += DIGICOLR_NATIVE_ONLY
} else {
    RESOURCES += viewer.qrc
}
target.path = /usr/bin
INSTALLS += target
win32: CONFIG += console
win32: LIBS += -lwinmm

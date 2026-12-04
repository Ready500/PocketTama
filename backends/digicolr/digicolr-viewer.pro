win32: QT += widgets
else: QT += quick
CONFIG += c++14
CONFIG -= app_bundle
TARGET = digicolr-viewer
SOURCES += main.cpp
RESOURCES += viewer.qrc
target.path = /usr/bin
INSTALLS += target
win32: CONFIG += console

win32: LIBS += -lwinmm

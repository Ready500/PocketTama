TEMPLATE = app
TARGET = core-smoke
CONFIG -= qt app_bundle
CONFIG += console
QMAKE_CFLAGS += -std=gnu11 -fno-strict-aliasing
INCLUDEPATH += ../src ../vendor/dlc
SOURCES += core_smoke.c ../src/session.c
include(../core.pri)

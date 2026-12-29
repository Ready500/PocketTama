TEMPLATE = app
TARGET = gpce4-native-probe
CONFIG += c++14 console
CONFIG -= app_bundle qt
SOURCES += gpce4-native-probe.cpp
include(../backends/digicolr/gpce4.pri)

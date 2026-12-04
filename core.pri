INCLUDEPATH += $$PWD/vendor/core
QMAKE_CFLAGS_RELEASE += -O3
SOURCES += $$PWD/vendor/core/cpu.c $$PWD/vendor/core/device.c $$PWD/vendor/core/disasm.c \
           $$PWD/vendor/core/lcd.c $$PWD/vendor/core/link.c $$PWD/vendor/core/mem.c \
           $$PWD/vendor/core/nfcpeer.c $$PWD/vendor/core/periph.c $$PWD/vendor/core/pn512.c \
           $$PWD/vendor/core/savepath.c $$PWD/vendor/core/state.c \
           $$PWD/vendor/dlc/dlc.c $$PWD/vendor/dlc/dlc_names_4u.c
win32:LIBS += -lws2_32
unix:LIBS += -lm
SOURCES += $$PWD/vendor/connection-v3/v3cpu.c $$PWD/src/connection.cpp
HEADERS += $$PWD/vendor/connection-v3/v3cpu.h
DISTFILES += $$PWD/vendor/connection-v3/v3lcd.inc $$PWD/vendor/connection-v3/v3ops.inc


# In-process Epson E0C6S46 (Tamagotchi Gen 1).
DEFINES += MINIZ_NO_ARCHIVE_WRITING_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES
SOURCES += $$PWD/src/p1core.c $$PWD/src/p1.cpp \
           $$PWD/vendor/miniz/miniz.c $$PWD/vendor/miniz/miniz_tinfl.c \
           $$PWD/vendor/miniz/miniz_tdef.c $$PWD/vendor/miniz/miniz_zip.c
HEADERS += $$PWD/src/p1core.h

include($$PWD/backends/digicolr/gpce4.pri)
SOURCES += $$PWD/src/digimoncolor.cpp

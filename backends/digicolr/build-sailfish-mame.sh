#!/bin/sh
# Run in a MAME mame0289 checkout in the Sailfish ARM64 build shell.
set -eu

test -f src/mame/handheld/generalplus_gpce4.cpp
test -f src/mame/handheld/hh_e0c6200.cpp

patch_dir=$(cd "$(dirname "$0")" && pwd)
apply_once() {
    if ! grep -Fq "$2" "$3"; then
        git apply --ignore-space-change --whitespace=nowarn "$patch_dir/$1"
    fi
}
apply_once mame-unsp-cached-fetch.patch 'm_cache.read_word(UNSP_LPC)' src/devices/cpu/unsp/unsp.cpp
apply_once mame-gpce4-irq-levels.patch 'm_irq_levels_known' src/devices/machine/generalplus_gpce4_soc.cpp
apply_once mame-gpce4-catchup.patch 'TAMAEMU_MIN_RNG_ITERATIONS' src/devices/cpu/unsp/unsp.cpp
apply_once mame-gpce4-catchup-timer-a.patch 'TAMAEMU_TIMER_A_SPARSE' src/devices/machine/generalplus_gpce4_soc.cpp
apply_once mame-gpce4-sleep-replay.patch 'dmc-replay-v1.ready' src/devices/cpu/unsp/unsp.cpp

if ! grep -q 'WL_EGL_PLATFORM=1.*Sailfish' scripts/src/3rdparty.lua; then
    sed -i '/"BGFX_CONFIG_RENDERER_OPENGLES=1",/a\                "WL_EGL_PLATFORM=1", -- Sailfish no-X11 EGL types' scripts/src/3rdparty.lua
fi

if ! grep -q 'Sailfish SDK compiler memory' src/frontend/mame/luaengine.cpp; then
    sed -i '1i #pragma GCC optimize("O0") // Sailfish SDK compiler memory' src/frontend/mame/luaengine.cpp
fi

cat > .sdk-compiler-memory.mk <<'MAKE_FLAGS'
obj/Release/src/frontend/mame/luaengine.o: private override ALL_CXXFLAGS += --param=ggc-min-expand=5 --param=ggc-min-heapsize=32768
MAKE_FLAGS

MAKEFILES="$PWD/.sdk-compiler-memory.mk" make -j2 linux REGENIE=1 \
    BUILDDIR=build ARCHITECTURE= SUBTARGET=digicolr \
    SOURCES=src/mame/handheld/generalplus_gpce4.cpp,src/mame/handheld/hh_e0c6200.cpp \
    OSD=sdl TARGETOS=linux PLATFORM=arm64 PTR64=1 LAYOUTS=src/mame/layout/hh_e0c6200_lcd.lay \
    NO_X11=1 NO_USE_XINPUT=1 NO_OPENGL=1 NO_USE_MIDI=1 NO_USE_PORTAUDIO=1 \
    NO_USE_PULSEAUDIO=1 NO_USE_PIPEWIRE=1 USE_QTDEBUG=0 \
    USE_PCAP=0 USE_TAPTUN=0 SYMBOLS=0 OPTIMIZE=1 NOWERROR=1

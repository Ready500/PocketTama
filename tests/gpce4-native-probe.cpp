// SPDX-License-Identifier: GPL-3.0-or-later
#include "gpce4.h"
#include "buttoninput.h"

#include <array>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>

static std::vector<uint8_t> load(const char *path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size != 0x10000 && size != 0x800000)
        return {};
    std::vector<uint8_t> data(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char *>(data.data()), size))
        return {};
    return data;
}

static bool testButtonQueue()
{
    DigimonButtonInput input;
    input.setMask(1);
    input.setMask(0);
    input.setMask(1);
    input.setMask(0);
    for (const uint8_t expected : {1, 0, 1, 0})
        for (unsigned frame = 0; frame < DigimonButtonInput::HoldFrames; ++frame)
            if (input.sample() != expected) return false;
    input.setMask(1);
    input.setMask(3);
    if (input.sample() != 3) return false;
    input.clear();
    return input.sample() == 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "Usage: gpce4-native-probe <internal ROM> <SPI flash>\n");
        return 2;
    }
    Gpce4 core(load(argv[1]), load(argv[2]));
    if (!core.valid()) {
        std::fprintf(stderr, "Expected 64 KiB internal ROM and 8 MiB SPI flash\n");
        return 2;
    }
    if (!testButtonQueue()) {
        std::fprintf(stderr, "Button queue lost a consecutive tap or chord\n");
        return 1;
    }
    unsigned nonuniform = 0;
    unsigned tones = 0;
    unsigned audibleFrames = 0;
    unsigned heldLcdFrames = 0;
    constexpr std::array<unsigned, 6> checkpoints{{60, 175, 200, 260, 320, 480}};
    std::array<uint32_t, checkpoints.size()> hashes{};
    unsigned checkpoint = 0;
    std::unique_ptr<Gpce4> restored;
    DigimonButtonInput input;
    for (unsigned frame = 0; frame < 600; ++frame) {
        const uint8_t tap = frame == 150 || frame == 300 ? 4 : frame == 180 ? 1 : frame == 240 ? 2 : 0;
        if (tap) {
            // Both host events arrive before the next emulated input sample.
            input.setMask(tap);
            input.setMask(0);
        }
        const auto buttons = input.sample();
        Gpce4::AudioFrame audio{};
        if (!core.advanceFrame(buttons, &audio)) {
            std::fprintf(stderr, "CPU stopped at frame %u, PC %06x, opcode %04x\n",
                         frame, unsigned(core.instructionAddress()), unsigned(core.opcode()));
            return 1;
        }
        if (restored && !restored->advanceFrame(buttons, nullptr, true)) {
            std::fprintf(stderr, "Restored CPU stopped at frame %u\n", frame + 1);
            return 1;
        }
        tones += core.toneHz() != 0;
        audibleFrames += std::any_of(audio.begin(), audio.end(), [](int16_t sample) { return sample != 0; });
        const auto first = core.pixel(0, 0);
        bool different = false;
        for (unsigned y = 0; y < Gpce4::Side && !different; ++y)
            for (unsigned x = 0; x < Gpce4::Side && !different; ++x)
                different = core.pixel(x, y) != first;
        nonuniform += different;
        const auto &settled = core.displayFrame();
        bool held = false;
        for (unsigned y = 0; y < Gpce4::Side && !held; ++y)
            for (unsigned x = 0; x < Gpce4::Side && !held; ++x)
                held = settled[y * Gpce4::Side + x] != core.pixel(x, y);
        heldLcdFrames += held;
        if (checkpoint < checkpoints.size() && frame + 1 == checkpoints[checkpoint]) {
            if (!different) {
                std::fprintf(stderr, "Expected LCD content at frame %u\n", frame + 1);
                return 1;
            }
            uint32_t hash = 2166136261u;
            for (unsigned y = 0; y < Gpce4::Side; ++y)
                for (unsigned x = 0; x < Gpce4::Side; ++x)
                    hash = (hash ^ core.pixel(x, y)) * 16777619u;
            if (checkpoint > 0 && hash == hashes[checkpoint - 1]) {
                std::fprintf(stderr, "LCD did not change at frame %u\n", frame + 1);
                return 1;
            }
            hashes[checkpoint++] = hash;
            std::printf("LCD frame %u, RGB565 hash %08x\n", frame + 1, unsigned(hash));
        }
        if (restored && restored->saveState() != core.saveState()) {
            std::fprintf(stderr, "Fast replay diverged at frame %u\n", frame + 1);
            return 1;
        }
        if (frame + 1 == 320) {
            const auto snapshot = core.saveState();
            restored = std::make_unique<Gpce4>(load(argv[1]), load(argv[2]));
            if (!restored->loadState(snapshot) || restored->saveState() != snapshot) {
                std::fprintf(stderr, "Could not restore the Digi-Egg checkpoint\n");
                return 1;
            }
            auto truncated = snapshot;
            truncated.pop_back();
            if (restored->loadState(truncated) || restored->saveState() != snapshot) {
                std::fprintf(stderr, "Truncated state altered the restored checkpoint\n");
                return 1;
            }
        }
    }
    if (!restored || restored->saveState() != core.saveState()) {
        std::fprintf(stderr, "Restored emulation diverged from continuous execution\n");
        return 1;
    }
    std::puts("Save/restore continued identically through frame 600");
    std::printf("%llu settled LCD updates, previous image held at %u frame boundaries\n",
                static_cast<unsigned long long>(core.displayRevision()), heldLcdFrames);
    std::printf("600 frames, %u with a nonuniform image, %u with PWM, PC %06x\n",
                nonuniform, tones, unsigned(core.pc()));
    std::printf("%u frames with nonzero PCM samples\n", audibleFrames);
    return tones && audibleFrames && core.displayRevision() >= checkpoints.size() ? 0 : 1;
}

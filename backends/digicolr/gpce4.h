// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "unsp.h"

#include <array>
#include <memory>
#include <vector>

class Gpce4
{
public:
    static constexpr unsigned Side = 96;
    static constexpr unsigned Clock = 96000000;
    static constexpr unsigned AudioRate = 48000;
    using AudioFrame = std::array<int16_t, AudioRate / 60>;

    Gpce4(std::vector<uint8_t> internalRom, std::vector<uint8_t> flashRom);
    bool valid() const;
    std::unique_ptr<Gpce4> powerCycle() const {
        return std::unique_ptr<Gpce4>(new Gpce4(rom, flash));
    }
    bool advanceFrame(uint8_t buttons, AudioFrame *audio = nullptr, bool fast = false);
    uint16_t pixel(unsigned x, unsigned y) const;
    const std::array<uint16_t, Side * Side> &displayFrame() const { return settledLcd; }
    uint64_t displayRevision() const { return lcdRevision; }
    unsigned toneHz() const;
    bool supportsKeepDisplayOn() const { return knownDisplayIdle; }
    // The address window is persisted, unlike the UI's frame revision.
    bool displaySleeping() const {
        return (asleep || !display) && (lcdCommand == 0x10 || lcdCommand == 0x28 || x1 != 255);
    }
    // During the LCD shutdown transition the firmware still ignores keys.
    bool readyForWake() const { return displaySleeping() && cycles - lastLcdWrite >= Clock; }
    void setKeepDisplayOn(bool enabled) { keepDisplayOn = enabled && knownDisplayIdle; }
    std::vector<uint8_t> saveState();
    bool loadState(std::vector<uint8_t> data);
    uint32_t pc() const { return cpu.pc(); }
    uint16_t opcode() const { return cpu.opcode(); }
    uint32_t instructionAddress() const { return cpu.instructionAddress(); }

    Gpce4(const Gpce4 &) = delete;
    Gpce4 &operator=(const Gpce4 &) = delete;

private:
    void transferState(std::vector<uint8_t> &data, bool loading);
    uint16_t read(uint32_t address);
    void write(uint32_t address, uint16_t data);
    void lcdWrite(uint8_t data);
    void settleLcd();
    uint8_t flashTransfer(uint8_t data);
    void updateInterrupts();
    void batchIdleLoop();

    std::vector<uint8_t> rom, flash;
    std::array<uint16_t, 0x1000> ram{};
    std::array<uint16_t, 0x100> io{};
    std::array<uint16_t, 256 * 256> lcd{};
    std::array<uint16_t, Side * Side> settledLcd{};
    uint64_t lcdRevision = 0, lastLcdWrite = 0;
    bool lcdDirty = false;
    Unsp cpu;
    uint64_t cycles = 0, deadline = 0, nextTimer = 4800;
    uint16_t irqLines = 0;
    uint8_t buttons = 0;
    bool knownIdleLoop = false;
    bool knownDisplayIdle = false, keepDisplayOn = false;
    double audioPhase = 0;
    double audioGain = 0;
    double audioFrequency = 0;
    uint16_t portB = 0;
    std::array<uint8_t, 8> flashRx{};
    uint32_t flashHead = 0, flashTail = 0;
    uint32_t flashAddress = 0, flashCount = 0;
    uint8_t flashCommand = 0;
    uint8_t lcdCommand = 0;
    bool display = false, asleep = true;
    uint32_t position = 0;
    uint32_t x = 0, y = 0, x0 = 0, y0 = 0, x1 = 255, y1 = 255;
    uint16_t parameter = 0;
    int16_t audioSample();
};

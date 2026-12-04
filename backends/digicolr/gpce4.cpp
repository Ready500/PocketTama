// SPDX-License-Identifier: GPL-3.0-or-later
#include "gpce4.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
uint16_t word(const std::vector<uint8_t> &rom, uint32_t offset)
{
    return offset + 1 < rom.size() ? rom[offset] | (rom[offset + 1] << 8) : 0xffff;
}

struct Timer {
    unsigned hz;
    uint8_t status;
    uint16_t flag;
};
constexpr Timer timers[] = {
    {20000, 0x51, 0x8000}, {1000, 0x51, 0x2000}, {2000, 0x54, 0x0200},
    {64, 0x54, 0x0004}, {2, 0x54, 0x0001},
};

// The state wire format uses fixed-width little-endian fields and no pointers
// or struct padding. The viewer supplies the version and integrity checks.
class StateCodec
{
public:
    StateCodec(std::vector<uint8_t> &data, bool loading) : data(data), loading(loading) {}

    template <typename T> void scalar(T &value)
    {
        uint64_t bits = value;
        if (loading) {
            bits = 0;
            for (unsigned i = 0; i < sizeof(T); ++i)
                bits |= uint64_t(data[offset++]) << (8 * i);
            value = T(bits);
        } else {
            for (unsigned i = 0; i < sizeof(T); ++i)
                data.push_back(uint8_t(bits >> (8 * i)));
        }
    }

    void scalar(bool &value)
    {
        uint8_t byte = value;
        scalar(byte);
        value = byte != 0;
    }

    template <typename... Fields> void fields(Fields &...values)
    {
        const int unpack[] = {0, (scalar(values), 0)...};
        (void)unpack;
    }

    template <typename Range> void array(Range &values)
    {
        for (auto &value : values) scalar(value);
    }

private:
    std::vector<uint8_t> &data;
    bool loading;
    std::size_t offset = 0;
};
}

Gpce4::Gpce4(std::vector<uint8_t> internalRom, std::vector<uint8_t> flashRom)
    : rom(std::move(internalRom)), flash(std::move(flashRom)),
      cpu(this,
          [](void *self, uint32_t address) { return static_cast<Gpce4 *>(self)->read(address); },
          [](void *self, uint32_t address, uint16_t data) { static_cast<Gpce4 *>(self)->write(address, data); })
{
    cpu.reset(0x4010);
    knownDisplayIdle = read(0x203825) == 0x965d && read(0x203829) == 0xd6e4;
    const auto opcodeHash = [this](uint32_t first, uint32_t last) {
        uint32_t hash = 2166136261u;
        for (auto address = first; address <= last; ++address)
            hash = (hash ^ read(address)) * 16777619u;
        return hash;
    };
    knownIdleLoop = opcodeHash(0x230321, 0x230328) == 0x11962b79u &&
                    opcodeHash(0x2002f4, 0x200343) == 0x53f9d7a4u;
}

bool Gpce4::valid() const
{
    return rom.size() == 0x10000 && flash.size() == 0x800000;
}

void Gpce4::transferState(std::vector<uint8_t> &data, bool loading)
{
    StateCodec codec(data, loading);
    auto &registers = cpu.state;
    codec.array(registers.m_r);
    codec.array(registers.m_secbank);
    codec.fields(registers.m_enable_irq, registers.m_enable_fiq, registers.m_fir_move,
                 registers.m_fiq, registers.m_irq, registers.m_sb, registers.m_aq,
                 registers.m_fra, registers.m_bnk, registers.m_ine, registers.m_pri,
                 registers.m_divq_bit, registers.m_divq_dividend, registers.m_divq_divisor,
                 registers.m_divq_a);
    codec.array(ram);
    codec.array(io);
    codec.array(lcd);
    codec.array(flashRx);
    codec.fields(cycles, deadline, nextTimer, portB, flashHead, flashTail, flashAddress,
                 flashCount, flashCommand, lcdCommand, display, asleep, position,
                 x, y, x0, y0, x1, y1, parameter);
}

std::vector<uint8_t> Gpce4::saveState()
{
    std::vector<uint8_t> data;
    if (valid() && !cpu.stopped()) transferState(data, false);
    return data;
}

bool Gpce4::loadState(std::vector<uint8_t> data)
{
    auto previous = saveState();
    if (previous.empty() || data.size() != previous.size()) return false;
    transferState(data, true);
    const auto &registers = cpu.state;
    if (x > 255 || y > 255 || x0 > 255 || x1 > 255 || y0 > 255 || y1 > 255 ||
        flashTail - flashHead > flashRx.size() || deadline > cycles || cycles - deadline >= Clock / 60 ||
        cycles > std::numeric_limits<uint64_t>::max() - Clock ||
        nextTimer <= cycles || nextTimer - cycles > Clock ||
        registers.m_r[Unsp::REG_PC] > 0xffff || registers.m_pri > 15 ||
        (registers.m_divq_bit > 15 && registers.m_divq_bit != std::numeric_limits<uint32_t>::max())) {
        transferState(previous, true);
        return false;
    }
    updateInterrupts();
    buttons = 0;
    audioPhase = audioGain = audioFrequency = 0;
    lastLcdWrite = cycles;
    lcdDirty = true;
    return true;
}

bool Gpce4::advanceFrame(uint8_t keys, AudioFrame *audio, bool fast)
{
    if (!valid())
        return false;

    buttons = keys & 7;
    auto sampleCycle = deadline + Clock / AudioRate;
    unsigned sample = 0;
    deadline += Clock / 60;
    const bool batch = fast && !audio && knownIdleLoop && !buttons;
    while (cycles < deadline && !cpu.stopped()) {
        if (batch && cpu.pc() == 0x230321)
            batchIdleLoop();
        const auto before = cycles;
        cycles += cpu.step(irqLines);
        if (audio && cycles >= sampleCycle && sample < audio->size()) {
            (*audio)[sample++] = audioSample();
            sampleCycle += Clock / AudioRate;
        }
        if (cycles < nextTimer)
            continue;
        nextTimer = deadline + Clock;
        for (const auto &timer : timers) {
            const unsigned period = Clock / timer.hz;
            const auto tick = cycles / period;
            const auto next = (tick + 1) * period;
            if (next < nextTimer)
                nextTimer = next;
            if (tick != before / period) {
                io[timer.status] |= timer.flag;
                updateInterrupts();
            }
        }
    }
    settleLcd();
    return !cpu.stopped();
}

void Gpce4::batchIdleLoop()
{
    // Same guarded V1 RNG loop as the reference catch-up patch. Leave one
    // iteration for the interpreter to reconstruct registers, flags and stack.
    constexpr uint64_t iterationCycles = 312; // Native interpreter cycle accounting.
    if (irqLines || cpu.state.m_irq || cpu.state.m_fiq || ram[0x0850] || io[0xe9])
        return;
    const auto available = (std::min(deadline, nextTimer) - cycles) / iterationCycles;
    if (available < 8) return;
    const auto seed = [this](unsigned address) {
        return uint32_t(ram[address]) | (uint32_t(ram[address + 1]) << 16);
    };
    const auto store = [this](unsigned address, uint32_t value) {
        ram[address] = uint16_t(value);
        ram[address + 1] = uint16_t(value >> 16);
    };
    uint32_t x = seed(0x0602), y = seed(0x0604), z = seed(0x0606), w = seed(0x0600);
    for (uint64_t i = 1; i < available; ++i) {
        const uint32_t t = x ^ (x << 11);
        x = y;
        y = z;
        z = w;
        w ^= (w >> 19) ^ t ^ (t >> 8);
    }
    store(0x0602, x);
    store(0x0604, y);
    store(0x0606, z);
    store(0x0600, w);
    cycles += (available - 1) * iterationCycles;
}

void Gpce4::updateInterrupts()
{
    const auto primary = io[0x50] & io[0x51];
    const auto secondary = io[0x53] & io[0x54];
    irqLines = ((primary & 0x8000) ? 2 : 0)
             | ((primary & 0x2000) ? 8 : 0)
             | ((primary & 0x0100) ? 16 : 0)
             | ((secondary & 0x0200) ? 128 : 0)
             | ((secondary & 0x0005) ? 256 : 0);
}

uint16_t Gpce4::read(uint32_t address)
{
    if (address < ram.size())
        return ram[address];
    if (address >= 0x4000 && address < 0x10000)
        return word(rom, 2 * (address - (address < 0xc000 ? 0x4000 : 0xc000)));
    if (address >= 0x200000 && address < 0x400000) {
        const auto bank = io[0xe9];
        return bank < 2 ? word(flash, 2 * (address - 0x200000) + bank * 0x400000u) : 0xffff;
    }
    if (address < 0x3000 || address >= 0x3100)
        return 0xffff;

    switch (address & 0xff) {
    case 0x00: case 0x01: return 0xffff & ~(buttons << 3);
    case 0x04: return 0xffef;
    case 0x71: return 0xffff;
    case 0x91: case 0x94: case 0x95: return 0;
    case 0x93: case 0xe3: return 0x8000;
    case 0xe0: return io[0xe0] & ~0x0800;
    case 0xe4:
        if (flashHead != flashTail)
            return flashRx[flashHead++ % flashRx.size()];
        return 0;
    case 0xe5: return 4;
    case 0xe6: return 0;
    default: return io[address & 0xff];
    }
}

void Gpce4::write(uint32_t address, uint16_t data)
{
    if (address < ram.size()) {
        // Preserve the verified English V1 daytime idle transition override.
        if (keepDisplayOn && address == 0x0c88 && data == 0x1d &&
            cpu.instructionAddress() == 0x203829 && ram[0x0cf1] == 0 && ram[address] == 4)
            return;
        ram[address] = data;
        return;
    }
    if (address < 0x3000 || address >= 0x3100)
        return;

    const unsigned reg = address & 0xff;
    if (reg == 0x51 || reg == 0x54)
        io[reg] &= ~data;
    else
        io[reg] = data;
    switch (reg) {
    case 0x04: case 0x05: portB = data; break;
    case 0x50: case 0x51: case 0x53: case 0x54: updateInterrupts(); break;
    case 0x92: lcdWrite(uint8_t(data)); break;
    case 0xe0:
        if (data & 0x0800) {
            flashCount = flashHead = flashTail = 0;
            flashAddress = 0;
        }
        break;
    case 0xe2: {
        const auto reply = flashTransfer(uint8_t(data));
        if (flashTail - flashHead < flashRx.size())
            flashRx[flashTail++ % flashRx.size()] = reply;
        break;
    }
    }
}

uint8_t Gpce4::flashTransfer(uint8_t data)
{
    const auto index = flashCount++;
    if (index == 0) {
        flashCommand = data;
        return 0;
    }
    if (flashCommand == 0x03 || flashCommand == 0x0b) {
        if (index <= 3)
            flashAddress = (flashAddress << 8) | data;
        else if (index > (flashCommand == 0x03 ? 3u : 4u)) {
            const auto address = flashAddress++ & 0x7fffff;
            return flash[address];
        }
    }
    return 0;
}

void Gpce4::lcdWrite(uint8_t data)
{
    settleLcd();
    lastLcdWrite = cycles;
    lcdDirty = true;
    if (!(portB & 0x0400)) {
        lcdCommand = data;
        position = 0;
        switch (data) {
        case 0x01: display = false; asleep = true; break;
        case 0x10: asleep = true; break;
        case 0x11: asleep = false; break;
        case 0x28: display = false; break;
        case 0x29: display = true; break;
        case 0x2c: x = x0; y = y0; break;
        }
        return;
    }

    if (position++ % 2 == 0) {
        parameter = uint16_t(data) << 8;
        return;
    }
    parameter |= data;
    switch (lcdCommand) {
    case 0x2a:
        if (position == 2) x0 = parameter & 0xff;
        if (position == 4) x1 = parameter & 0xff;
        break;
    case 0x2b:
        if (position == 2) y0 = parameter & 0xff;
        if (position == 4) y1 = parameter & 0xff;
        break;
    case 0x2c:
        lcd[y * 256 + x] = parameter;
        if (x >= x1) {
            x = x0;
            y = y >= y1 ? y0 : y + 1;
        } else {
            ++x;
        }
        break;
    }
}

void Gpce4::settleLcd()
{
    // A transfer can span a 60 Hz frame boundary. Publish only after the
    // firmware has left the LCD bus idle for three emulated milliseconds.
    constexpr uint64_t quietCycles = Clock / 1000 * 3;
    if (!lcdDirty || cycles - lastLcdWrite < quietCycles) return;
    lcdDirty = false;
    bool changed = false;
    for (unsigned y = 0; y < Side; ++y) {
        for (unsigned x = 0; x < Side; ++x) {
            auto &target = settledLcd[y * Side + x];
            const auto value = pixel(x, y);
            changed |= target != value;
            target = value;
        }
    }
    if (changed) ++lcdRevision;
}

uint16_t Gpce4::pixel(unsigned x, unsigned y) const
{
    return display && !asleep && x < Side && y < Side ? lcd[(y + 18) * 256 + x] : 0;
}

unsigned Gpce4::toneHz() const
{
    return io[0x20] && io[0x12] ? 24000000 / (65536 - io[0x12]) : 0;
}

int16_t Gpce4::audioSample()
{
    // Use the Connection V3 piezo envelope and pitch ramp with the GPCE4 timer pitch.
    static const double attack = 1.0 - std::exp(-1.0 / (0.0007 * AudioRate));
    static const double release = 1.0 - std::exp(-1.0 / (0.0025 * AudioRate));
    static const double pitchRamp = 1.0 - std::exp(-1.0 / (0.0008 * AudioRate));
    constexpr double twoPi = 6.283185307179586;
    const unsigned hz = toneHz();
    const bool active = hz && hz < AudioRate / 2;
    if (active && audioGain <= 0.5) audioFrequency = hz;
    audioGain += active ? (8000.0 - audioGain) * attack : -audioGain * release;
    if (active) audioFrequency += (hz - audioFrequency) * pitchRamp;
    if (audioGain <= 0.5) return 0;

    const double step = audioFrequency / AudioRate;
    audioPhase += step;
    if (audioPhase >= 1.0) audioPhase -= 1.0;
    const double phase = twoPi * audioPhase;
    // Fade overtones out before Nyquist to avoid aliases.
    const double third = 0.30 * std::max(0.0, std::min(1.0, (0.5 - 3 * step) / 0.06));
    const double fifth = 0.15 * std::max(0.0, std::min(1.0, (0.5 - 5 * step) / 0.06));
    return int16_t(audioGain * (std::sin(phase) + third * std::sin(3 * phase) + fifth * std::sin(5 * phase)));
}

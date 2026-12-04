// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <deque>

class DigimonButtonInput
{
public:
    // The V1 firmware can miss one- or two-frame pulses. Four samples
    // also cover the polling phase when confirming the startup screen.
    static constexpr unsigned HoldFrames = 4;

    void setMask(uint8_t mask)
    {
        const auto last = queued.empty() ? current : queued.back();
        if (mask == last) return;
        if (!queued.empty()) {
            const auto prior = queued.size() > 1 ? queued[queued.size() - 2] : current;
            // Combine keys pressed (or released) together before the next
            // sample. Keep reversals so a complete tap still reaches the CPU.
            if (((prior & last) == prior && (last & mask) == last) ||
                ((prior & last) == last && (last & mask) == mask)) {
                queued.back() = mask;
                return;
            }
        }
        queued.push_back(mask);
    }

    uint8_t sample()
    {
        if (!framesLeft && !queued.empty()) {
            current = queued.front();
            queued.pop_front();
            framesLeft = HoldFrames;
        }
        if (framesLeft) --framesLeft;
        return current;
    }

    void clear()
    {
        queued.clear();
        current = 0;
        framesLeft = 0;
    }

private:
    std::deque<uint8_t> queued;
    uint8_t current = 0;
    unsigned framesLeft = 0;
};

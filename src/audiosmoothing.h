#pragma once

#include <QByteArray>
#include <QtEndian>
#include <cmath>

class AudioSmoothing
{
public:
    void reset() { level = 0; }

    // A mild low-pass response softens digital edges while preserving every
    // sample's place in the emulated timeline. Keep state across PCM blocks.
    void process(QByteArray &mono, int rate)
    {
        const double gain = 1.0 - std::exp(-2.0 * 3.141592653589793 * 6500.0 / rate);
        auto *data = reinterpret_cast<uchar *>(mono.data());
        for (int i = 0; i + 1 < mono.size(); i += 2) {
            const auto sample = qFromLittleEndian<qint16>(data + i);
            level += gain * (sample - level);
            qToLittleEndian<qint16>(qint16(std::lround(level)), data + i);
        }
    }

private:
    double level = 0;
};

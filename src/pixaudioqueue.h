#pragma once

namespace PixAudio {
// Slow the producer before a backlog grows. Preserve every sample,
// including the silence that separates consecutive notes.
inline bool backpressure(bool held, int bytes, int rate, int channels, int packets)
{
    const int bytesPerSecond = rate * channels * 2;
    return packets >= (held ? 4 : 12)
        || bytes >= bytesPerSecond * (held ? 60 : 160) / 1000;
}
}

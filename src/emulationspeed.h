#pragma once

// Zero removes the live pacing limit. Never multiply a peripheral clock.
inline int emulationSpeed(int requested)
{
    switch (requested) {
    case 0: case 2: case 4: case 5: case 10: case 30: case 60: return requested;
    default: return 1;
    }
}

#include "session.h"
#include <stdlib.h>
#include <string.h>

int tama_open(TamaSession *session, const DeviceProfile *device,
              const uint8_t *data, size_t size)
{
    if (!device || !device_check(device, stderr) ||
        size < 0x1000 || size > device->rom_size)
        return 0;
    uint32_t offset = device->ttbr_reset - device->rom_base;
    if (offset + 4 > size) return 0;
    uint32_t reset = (uint32_t)data[offset] |
                     (uint32_t)data[offset + 1] << 8 |
                     (uint32_t)data[offset + 2] << 16 |
                     (uint32_t)data[offset + 3] << 24;
    if (reset < device->rom_base || (reset & 1) ||
        reset - device->rom_base >= size - 1)
        return 0;

    uint8_t *rom = calloc(1, device->rom_size);
    if (!rom) return 0;
    memcpy(rom, data, size);
    tama_close(session);
    session->core.dev = *device;
    session->core.rom = rom;
    session->core.cmu.osc3_hz = device->osc3_hz;
    session->core.rtc_mult = 1;
    cpu_reset(&session->core);
    return 1;
}

void tama_close(TamaSession *session)
{
    free(session->core.rom);
    memset(session, 0, sizeof *session);
}

int tama_frame(TamaSession *session, uint8_t buttons)
{
    Emu *e = &session->core;
    if (!e->rom || e->stopped) return 0;
    session->deadline += 1.0 / 60.0;
    double clock = e->cmu.mclk_hz > 0 ? e->cmu.mclk_hz : e->dev.osc3_hz;
    uint64_t limit = e->cycles + (uint64_t)(clock / 60.0) + 100000;
    periph_buttons(e, buttons);
    while (e->emu_secs < session->deadline && e->cycles < limit && !e->stopped) {
        cpu_step(e);
        clock = e->cmu.mclk_hz > 0 ? e->cmu.mclk_hz : e->dev.osc3_hz;
        session->tick_cycles = clock > 1000000 ? 256 : 8;
        if (e->cycles - e->last_tick >= session->tick_cycles) {
            periph_tick(e, (uint32_t)(e->cycles - e->last_tick));
            e->last_tick = e->cycles;
        }
    }
    return !e->stopped;
}

int tama_catchup_frames(TamaSession *session, unsigned frames)
{
    // Keep frame boundaries and peripheral tick ordering identical to live play.
    for (unsigned i = 0; i < frames; ++i)
        if (!tama_frame(session, 0)) return 0;
    return !session->core.stopped;
}

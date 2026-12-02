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

static int run_frame(TamaSession *session, uint8_t buttons, int catchup, unsigned frames)
{
    Emu *e = &session->core;
    if (!e->rom || e->stopped) return 0;
    session->deadline += frames / 60.0;
    double clock = e->cmu.mclk_hz > 0 ? e->cmu.mclk_hz : e->dev.osc3_hz;
    uint64_t limit = e->cycles + (uint64_t)(clock * frames / 60.0) + 100000;
    periph_buttons(e, buttons);
    int ticked = 0;
    while (e->emu_secs < session->deadline && e->cycles < limit && !e->stopped) {
        if (catchup && e->halted && !e->pending_irq && !e->wake_req) {
            const uint32_t interval = clock > 1000000 ? 256 : 16;
            uint64_t available = limit - e->cycles;
            if (!e->halt_hard) {
                const uint64_t before_wake = e->wake_at > e->cycles ? e->wake_at - e->cycles - 1 : 0;
                if (available > before_wake) available = before_wake;
            }
            if (ticked && e->cycles == e->last_tick && available >= interval) {
                const double frame_cycles = (session->deadline - e->emu_secs) * clock;
                if (frame_cycles < available) available = (uint64_t)frame_cycles;
                const uint32_t idle = periph_idle_cycles(e, (uint32_t)available, interval);
                if (idle) {
                    e->cycles += idle;
                    periph_tick(e, idle);
                    e->last_tick = e->cycles;
                    continue;
                }
            }
            // Coalesce the CPU's 16-cycle idle steps until the next normal tick.
            const uint32_t tick = clock > 1000000 ? 256 : 8;
            const uint64_t elapsed = e->cycles - e->last_tick;
            uint64_t until_tick = elapsed < tick ? (tick - elapsed + 15) / 16 * 16 : 16;
            if (until_tick > available) until_tick = available / 16 * 16;
            if (until_tick > 16) e->cycles += until_tick - 16;
        }
        cpu_step(e);
        clock = e->cmu.mclk_hz > 0 ? e->cmu.mclk_hz : e->dev.osc3_hz;
        session->tick_cycles = clock > 1000000 ? 256 : 8;
        if (e->cycles - e->last_tick >= session->tick_cycles) {
            periph_tick(e, (uint32_t)(e->cycles - e->last_tick));
            e->last_tick = e->cycles;
            ticked = 1;
        }
    }
    return !e->stopped;
}

int tama_frame(TamaSession *session, uint8_t buttons)
{
    return run_frame(session, buttons, 0, 1);
}

int tama_catchup_frames(TamaSession *session, unsigned frames)
{
    return run_frame(session, 0, 1, frames);
}


#include "session.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; }

int main(void)
{
    const DeviceProfile *p = device_find("idl");
    CHECK(p);
    static uint8_t rom[0x401000] = {0};
    uint32_t offset = p->ttbr_reset - p->rom_base;
    uint32_t reset = p->ttbr_reset + 8;
    for (unsigned i = 0; i < 4; ++i) rom[offset + i] = (uint8_t)(reset >> (i * 8));
    rom[offset + 9] = 0x1e; /* S1C33 jp to the current instruction */

    static TamaSession run, reopened;
    CHECK(!tama_open(&run, p, rom, 12));
    CHECK(!tama_open(&run, device_find("id"), rom, sizeof rom));
    CHECK(tama_open(&run, p, rom, sizeof rom));
    CHECK(run.core.pc == reset);
    for (int i = 0; i < 60; ++i) CHECK(tama_frame(&run, 3));
    CHECK(fabs(run.core.emu_secs - 1.0) < 0.02);
    CHECK(run.core.btn_mask == 3);
    CHECK(tama_frame(&run, 0));
    CHECK(run.core.btn_mask == 0);

    static uint32_t fb[PANEL_W * PANEL_H];
    int width, height;
    run.core.lcd.sleep_out = run.core.lcd.disp_on = 1;
    run.core.lcd.gram[0][0] = 0xf800;
    lcd_render(&run.core, fb, &width, &height);
    CHECK(width == 128 && height == 128 && fb[0] == 0xffff0000);

    uint8_t *state = NULL;
    size_t size = 0;
    CHECK(state_encode(&run.core, "test", &state, &size, NULL, 0));
    CHECK(tama_open(&reopened, p, rom, sizeof rom));
    CHECK(state_decode(&reopened.core, state, size, "wrong-build", NULL, 0) == STATE_REJECTED);
    CHECK(state_decode(&reopened.core, state, size - 1, "test", NULL, 0) == STATE_REJECTED);
    CHECK(state_decode(&reopened.core, state, size, "test", NULL, 0) == STATE_LOADED);
    reopened.deadline = reopened.core.emu_secs;
    CHECK(reopened.core.cycles == run.core.cycles && reopened.core.pc == reset);
    CHECK(reopened.core.lcd.gram[0][0] == 0xf800);
    CHECK(tama_frame(&reopened, 4));
    CHECK(reopened.core.btn_mask == 4 && reopened.core.emu_secs > run.core.emu_secs);
    free(state);
    tama_close(&reopened);
    tama_close(&run);
    puts("Synthetic iD L core test passed");
    return 0;
}


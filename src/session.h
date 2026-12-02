#ifndef TAMA_SESSION_H
#define TAMA_SESSION_H
#include "emu.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    Emu core;
    double deadline;
    uint32_t tick_cycles;
} TamaSession;

int tama_open(TamaSession *session, const DeviceProfile *device,
              const uint8_t *data, size_t size);
void tama_close(TamaSession *session);
int tama_frame(TamaSession *session, uint8_t buttons);
int tama_catchup_frames(TamaSession *session, unsigned frames);

#ifdef __cplusplus
}
#endif
#endif

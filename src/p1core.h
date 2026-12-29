#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void p1_open(const uint8_t *rom, size_t size, int digimon);
void p1_hardware_reset(void);
void p1_set_age_speed(unsigned multiplier);
int p1_run(uint32_t ticks);
void p1_keys(unsigned mask);
int p1_segment(int common, int segment);
double p1_frequency(void);
size_t p1_state_size(void);
void p1_save(void *bytes);
int p1_load(const void *bytes);
#ifdef __cplusplus
}
#endif

// SPDX-License-Identifier: GPL-3.0-or-later
/* Chime timer. Phase is in 1/24000 timer cycles, not host clock units. */
struct pwm {
    uint32_t control, period, compare, output, tail_period, tail_compare;
    uint64_t phase, tail_phase;
    int gain, history[4];
    unsigned used;
    int16_t samples[480];
};

static void pwm_write(struct pwm *p, unsigned off, uint32_t v)
{
    switch (off) {
    case 0:
        if (!(p->control & 1) && (v & 1)) p->phase = 0;
        p->control = v;
        break;
    case 28: p->compare = v; break;
    case 36: p->period = v; p->phase = 0; break;
    case 52: p->output = v; break;
    }
}

static void pwm_tick(struct pwm *p)
{
    int on = (p->control & 1) && (p->output & 2) && p->compare && p->compare < p->period;
    /* Preserve packet boundaries and drain both the release and FIR tail. */
    if (!on && !p->gain && !(p->history[0] | p->history[1] | p->history[2] | p->history[3])) {
        memset(p->samples + p->used, 0, 24 * sizeof p->samples[0]);
        p->used += 24;
        return;
    }
    if (on) {
        p->tail_period = p->period;
        p->tail_compare = p->compare;
        p->tail_phase = p->phase;
    }
    uint64_t cycle = 24000ull*p->tail_period, threshold = 24000ull*p->tail_compare;
    unsigned step = cycle ? 12000000 % cycle : 0;
    uint64_t base = cycle ? 12000000 / cycle * threshold : 0;
    int bias = cycle ? 21000 * threshold / cycle : 0;
    int *h = p->history;
    for (int i = 0; i < 24; ++i) {
        int x = 0;
        if (on || p->gain) {
            uint64_t phase = p->tail_phase, end = phase + step;
            uint64_t low = base;
            if (phase < threshold) low += (end < threshold ? end : threshold) - phase;
            if (end >= cycle) {
                end -= cycle;
                low += end < threshold ? end : threshold;
            }
            p->tail_phase = end;
            if (!on) --p->gain;
            else if (p->gain < 48) ++p->gain;
            x = (bias - (int)(21000 * low / 12000000)) * p->gain;
            x = (x - (x < 0 ? 47 : 0)) / 48;
        }
        p->samples[p->used++] = (h[0]+4*(h[1]+h[3])+6*h[2]+x+8) >> 4;
        h[0]=h[1]; h[1]=h[2]; h[2]=h[3]; h[3]=x;
    }
    if (on) p->phase = p->tail_phase;
}

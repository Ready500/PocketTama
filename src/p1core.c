#include "p1core.h"
#include <string.h>

/* Keep the upstream core in this translation unit and namespace its API. */
#define cpu_add_bp p1_cpu_add_bp
#define cpu_free_bp p1_cpu_free_bp
#define cpu_set_speed p1_cpu_set_speed
#define cpu_get_state p1_cpu_get_state
#define cpu_get_depth p1_cpu_get_depth
#define cpu_set_input_pin p1_cpu_set_input_pin
#define cpu_sync_ref_timestamp p1_cpu_sync_ref_timestamp
#define cpu_refresh_hw p1_cpu_refresh_hw
#define cpu_reset p1_cpu_reset
#define cpu_init p1_cpu_init
#define cpu_release p1_cpu_release
#define cpu_step p1_cpu_step
#define g_hal p1_hal

static uint8_t dots[16][51];
static int p1_digimon;
static uint32_t p1_age_clock_period;
static uint32_t p1_shot_end;
static int p1_shot;
static void p1_dot(unsigned segment, unsigned common, unsigned value)
{
    if (common < 16 && segment < 51) dots[common][segment] = value != 0;
}

#include "../vendor/tamalib/cpu.c"
#include "../vendor/tamalib/hw.c"

static u12_t program[8192];
static uint32_t target_tick;
static unsigned keys;
static double frequency;
static bool_t sounding;
static timestamp_t timestamp(void) { return 0; }
static bool_t log_enabled(log_level_t level) { (void)level; return 0; }
static void no_log(log_level_t level, char *message, ...) { (void)level; (void)message; }
static void matrix(u8_t x, u8_t y, bool_t value) { (void)x; (void)y; (void)value; }
static void icon(u8_t index, bool_t value) { (void)index; (void)value; }
static void tone(u32_t value) { frequency = value / 10.0; }
static void play(bool_t value) { sounding = value; }
static hal_t host = {
    .get_timestamp = timestamp, .is_log_enabled = log_enabled, .log = no_log,
    .set_lcd_matrix = matrix, .set_lcd_icon = icon, .set_frequency = tone,
    .play_frequency = play,
};
hal_t *g_hal = &host;

/* Fixed-width fields, independent of upstream pointer layout. */
typedef struct {
    uint32_t registers[8], timers[13], frequency, fraction, depth, halted, cycles;
    uint8_t memory[MEM_BUFFER_SIZE], interrupts[INT_SLOT_NUM][3], input[INPUT_PORT_NUM];
} P1State;

void p1_open(const uint8_t *rom, size_t size, int digimon)
{
    p1_digimon = digimon;
    p1_age_clock_period = p1_digimon ? TIMER_4HZ_PERIOD : TIMER_2HZ_PERIOD;
    p1_shot = 0;
    memset(dots, 0, sizeof dots);
    memset(program, 0xff, sizeof program);
    for (unsigned i = 0; i < size / 2 && i < sizeof program / sizeof *program; ++i)
        program[i] = ((rom[2*i] << 8) | rom[2*i+1]) & 0x0fff;
    p1_hardware_reset();
}

void p1_hardware_reset(void)
{
    memset(dots, 0, sizeof dots);
    p1_shot = 0;
    tick_counter = target_tick = call_depth = scaled_cycle_accumulator = previous_cycles = cpu_halted = 0;
    clk_timer_2hz_timestamp = clk_timer_4hz_timestamp = clk_timer_8hz_timestamp = 0;
    clk_timer_16hz_timestamp = clk_timer_32hz_timestamp = clk_timer_64hz_timestamp = 0;
    clk_timer_128hz_timestamp = clk_timer_256hz_timestamp = prog_timer_timestamp = 0;
    prog_timer_enabled = prog_timer_data = prog_timer_rld = 0;
    for (unsigned i = 0; i < INT_SLOT_NUM; ++i)
        interrupts[i].factor_flag_reg = interrupts[i].mask_reg = interrupts[i].triggered = 0;
    memset(inputs, 0, sizeof inputs);
    keys = 0;
    sounding = 0;
    frequency = p1_digimon ? 4096 : 0;
    cpu_init(program, NULL, 32768);
    hw_init();
    cpu_set_speed(0);
}

void p1_set_age_speed(unsigned multiplier)
{
    const uint32_t base_period = p1_digimon ? TIMER_4HZ_PERIOD : TIMER_2HZ_PERIOD;
    const uint32_t period = (base_period + multiplier / 2) / multiplier;
    if (period == p1_age_clock_period) return;
    uint32_t *timestamp = p1_digimon ? &clk_timer_4hz_timestamp : &clk_timer_2hz_timestamp;
    const uint32_t elapsed = tick_counter - *timestamp;
    *timestamp = tick_counter - elapsed * period / p1_age_clock_period;
    p1_age_clock_period = period;
}

int p1_run(uint32_t ticks)
{
    target_tick += ticks;
    while ((int32_t)(target_tick - tick_counter) > 0)
        if (cpu_step()) return 0;
    return 1;
}

void p1_keys(unsigned mask)
{
    for (unsigned i = 0; i < 4; ++i)
        if ((keys ^ mask) & (1u << i))
            hw_set_button((button_t)i, (mask & (1u << i)) ? BTN_STATE_PRESSED : BTN_STATE_RELEASED);
    keys = mask;
}

int p1_segment(int common, int segment)
{
    if (p1_digimon) {
        const unsigned control = GET_IO_MEMORY(memory, REG_LCD_CTRL);
        if ((control & 8) || (common >= 8 && (control & 2))) return 0;
        if (control & 4) return 1;
    }
    return dots[common][segment];
}
double p1_frequency(void)
{
    if (p1_shot && (int32_t)(tick_counter - p1_shot_end) >= 0) p1_shot = 0;
    return sounding || p1_shot ? frequency : 0;
}
size_t p1_state_size(void) { return sizeof(P1State); }

#define P1_FIELDS(F) \
    F(registers[0],pc) F(registers[1],x) F(registers[2],y) F(registers[3],a) \
    F(registers[4],b) F(registers[5],np) F(registers[6],sp) F(registers[7],flags) \
    F(timers[0],tick_counter) F(timers[1],clk_timer_2hz_timestamp) F(timers[2],clk_timer_4hz_timestamp) \
    F(timers[3],clk_timer_8hz_timestamp) F(timers[4],clk_timer_16hz_timestamp) F(timers[5],clk_timer_32hz_timestamp) \
    F(timers[6],clk_timer_64hz_timestamp) F(timers[7],clk_timer_128hz_timestamp) F(timers[8],clk_timer_256hz_timestamp) \
    F(timers[9],prog_timer_timestamp) F(timers[10],prog_timer_enabled) F(timers[11],prog_timer_data) F(timers[12],prog_timer_rld) \
    F(frequency,cpu_frequency) F(fraction,scaled_cycle_accumulator) F(depth,call_depth) F(halted,cpu_halted) F(cycles,previous_cycles)

void p1_save(void *bytes)
{
    P1State s = {0};
#define SAVE(field,value) s.field = value;
    P1_FIELDS(SAVE)
#undef SAVE
    // Store clock phase in normal-speed ticks for compatibility with existing saves.
    const unsigned age_timer = p1_digimon ? 2 : 1;
    const uint32_t base_period = p1_digimon ? TIMER_4HZ_PERIOD : TIMER_2HZ_PERIOD;
    s.timers[age_timer] = tick_counter -
        (tick_counter - s.timers[age_timer]) * base_period / p1_age_clock_period;
    memcpy(s.memory, memory, sizeof memory);
    for (unsigned i = 0; i < INT_SLOT_NUM; ++i) {
        s.interrupts[i][0] = interrupts[i].factor_flag_reg;
        s.interrupts[i][1] = interrupts[i].mask_reg;
        s.interrupts[i][2] = interrupts[i].triggered;
    }
    for (unsigned i = 0; i < INPUT_PORT_NUM; ++i) s.input[i] = inputs[i].states;
    memcpy(bytes, &s, sizeof s);
}

int p1_load(const void *bytes)
{
    P1State s;
    memcpy(&s, bytes, sizeof s);
    if (s.registers[0] >= 8192 || (s.frequency != OSC1_FREQUENCY && s.frequency != OSC3_FREQUENCY) ||
        s.cycles > 16 || s.fraction >= s.frequency) return 0;
#define LOAD(field,value) value = s.field;
    P1_FIELDS(LOAD)
#undef LOAD
    p1_age_clock_period = p1_digimon ? TIMER_4HZ_PERIOD : TIMER_2HZ_PERIOD;
    memcpy(memory, s.memory, sizeof memory);
    for (unsigned i = 0; i < INT_SLOT_NUM; ++i) {
        interrupts[i].factor_flag_reg = s.interrupts[i][0];
        interrupts[i].mask_reg = s.interrupts[i][1];
        interrupts[i].triggered = s.interrupts[i][2];
    }
    for (unsigned i = 0; i < INPUT_PORT_NUM; ++i) inputs[i].states = s.input[i];
    keys = (~inputs[0].states & 1u) << 2 | (~inputs[0].states & 2u) |
           (~inputs[0].states & 4u) >> 2 | (~inputs[0].states & 8u);
    p1_keys(0);
    target_tick = tick_counter;
    cpu_refresh_hw();
    return 1;
}

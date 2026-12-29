/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

static inline unsigned clip8(int x)
{
    return x < 0 ? 0u : (x > 255 ? 255u : (unsigned)x);
}

#ifdef _WIN32
#define PIX_EXPORT __declspec(dllexport)
#else
#define PIX_EXPORT __attribute__((visibility("default")))
#endif

typedef void (*instruction_callback)(void);

/* Convert one scaler DMA block in place. Both lumas share the original
 * chroma, so read all four bytes before writing either output pixel. */
PIX_EXPORT
void pix_yuyv565(uint8_t *data, size_t size)
{
    for (size_t i = 0; i + 3 < size; i += 4) {
        int u = data[i + 1] - 128, v = data[i + 3] - 128;
        for (size_t j = i; j < i + 4; j += 2) {
            int y = 298 * (data[j] < 16 ? 0 : data[j] - 16) + 128;
            unsigned r = clip8((y + 409*v) >> 8);
            unsigned g = clip8((y - 100*u - 208*v) >> 8);
            unsigned b = clip8((y + 516*u) >> 8);
            unsigned pixel = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3);
            data[j] = (uint8_t)pixel;
            data[j+1] = (uint8_t)(pixel >> 8);
        }
    }
}
typedef void (*fast_path_callback)(uint64_t);
typedef int (*register_reader)(void *, int, void *);
typedef int (*register_writer)(void *, int, const void *);
typedef int (*memory_reader)(void *, uint64_t, void *, size_t);
typedef int (*memory_writer)(void *, uint64_t, const void *, size_t);

struct memory_api {
    memory_reader read;
    memory_writer write;
};

typedef void (*lcd_transfer_callback)(uint32_t mode, uint32_t data);

struct lcd_write_api {
    memory_reader read;
    lcd_transfer_callback transfer;
    uint64_t data_address;
};

PIX_EXPORT
void pix_lcd_control_write(void *cpu, int access, uint64_t address, int size,
                           int64_t value, const struct lcd_write_api *api)
{
    (void)access;
    (void)address;
    if (size != 4)
        return;

    const uint32_t mode = (uint32_t)value & 0x1f;
    if (mode == 5 || mode == 7 || mode == 0x0f) {
        uint32_t data;
        if (!api->read(cpu, api->data_address, &data, sizeof(data)))
            api->transfer(mode, data);
    }
}

PIX_EXPORT
void pix_lcd_control_read(void *cpu, int access, uint64_t address, int size,
                          int64_t value, const struct memory_api *api)
{
    (void)access;
    (void)value;
    uint32_t control;
    if (size == 4 && !api->read(cpu, address, &control, sizeof(control)) && (control & 1)) {
        control &= ~1u;
        api->write(cpu, address, &control, sizeof(control));
    }
}

struct exception_api {
    register_reader read_reg;
    register_writer write_reg;
    memory_reader read_mem;
    memory_writer write_mem;
    int frame_regs[8];
    int control;
    int msp;
    int psp;
};

#define CHECK(call) do { int error = (call); if (error) return -error; } while (0)

PIX_EXPORT
int pix_exception_entry(void *cpu, const struct exception_api *api, uint32_t vector)
{
    uint32_t table, handler, control, sp, frame[8];
    CHECK(api->read_mem(cpu, 0xe000ed08, &table, 4));
    CHECK(api->read_mem(cpu, table + vector * 4, &handler, 4));
    if (!(handler & 1))
        return 0;
    CHECK(api->read_reg(cpu, api->control, &control));
    int stack = control & 2 ? api->psp : api->msp;
    CHECK(api->read_reg(cpu, stack, &sp));
    for (int i = 0; i < 8; ++i)
        CHECK(api->read_reg(cpu, api->frame_regs[i], &frame[i]));
    uint32_t xpsr = (frame[7] & 0xf9000000) | vector;
    uint32_t lr = control & 2 ? 0xfffffffd : 0xfffffff9;
    frame[7] = (frame[7] & ~(1u << 9)) | ((sp & 4) << 7);
    uint32_t aligned = (sp - 32) & ~7u;
    CHECK(api->write_mem(cpu, aligned, frame, sizeof(frame)));
    CHECK(api->write_reg(cpu, stack, &aligned));
    CHECK(api->write_reg(cpu, api->frame_regs[5], &lr));
    CHECK(api->write_reg(cpu, api->frame_regs[7], &xpsr));
    CHECK(api->write_reg(cpu, api->frame_regs[6], &handler));
    return 1;
}

struct run_api {
    int (*start)(void *, uint64_t, uint64_t, uint64_t, size_t);
    const struct exception_api *frame;
    uint32_t vector, handler;
    uint32_t *active, *pending;
    uint64_t pendsv_count;
};

/* Finish the current the CPU run before changing the PC. The instruction
 * hook owns the budget and sets vector only when yielding to an IRQ. */
PIX_EXPORT int pix_run_until_irq(void *cpu, struct run_api *run, uint32_t entry)
{
    for (;;) {
        run->vector = run->handler = 0;
        CHECK(run->start(cpu, entry, 0xffffffffu, 0, 0));
        if (!run->vector)
            return 0;
        int status = pix_exception_entry(cpu, run->frame, run->vector);
        if (status != 1) return status;
        CHECK(run->frame->read_reg(cpu, run->frame->frame_regs[6], &run->handler));
        /* PendSV has no peripheral work. Keep the same stop / restart
         * boundary, pending flags and guest exception frame as Python. */
        if (run->vector != 14 || !run->pending) return 1;
        *run->active = 14;
        *run->pending &= ~(1u << 28);
        ++run->pendsv_count;
        entry = run->handler | 1;
    }
}

PIX_EXPORT
int pix_exception_return(void *cpu, const struct exception_api *api, int use_psp)
{
    uint32_t sp, frame[8], control;
    int stack = use_psp ? api->psp : api->msp;
    CHECK(api->read_reg(cpu, stack, &sp));
    CHECK(api->read_mem(cpu, sp, frame, sizeof(frame)));
    if (!(frame[7] & (1u << 24)) || (frame[7] & 0x1ff))
        return 0;
    sp += 32 + ((frame[7] >> 7) & 4);
    CHECK(api->write_reg(cpu, stack, &sp));
    CHECK(api->read_reg(cpu, api->control, &control));
    frame[7] &= ~(1u << 9);
    control = (control & ~2u) | (use_psp ? 2 : 0);
    CHECK(api->write_reg(cpu, api->frame_regs[7], &frame[7]));
    CHECK(api->write_reg(cpu, api->control, &control));
    for (int i = 0; i < 6; ++i)
        CHECK(api->write_reg(cpu, api->frame_regs[i], &frame[i]));
    frame[6] |= 1;
    CHECK(api->write_reg(cpu, api->frame_regs[6], &frame[6]));
    return 1;
}

struct instruction_gate {
    uint64_t executed;
    uint64_t deadline;
    uint32_t force;
    uint32_t poll_window;
    instruction_callback service;
    register_reader read_register;
    int xpsr;
    int primask;
    int faultmask;
    int basepri;
    uint32_t highest_priority;
    fast_path_callback fast_path;
    memory_reader read_memory;
    memory_writer write_memory;
    uint32_t pending_status;
    uint32_t exception_active;
    register_writer write_register;
    int r0;
    struct run_api *run;
    int (*stop)(void *);
    uint64_t native_returns;
    uint32_t buttons, shutter_idle, touch_reads;
    uint32_t sole_irq;
    uint32_t pend_dispatch, pend_priority;
    uint32_t isolated_tick, tick_priority, tick_taken;
    uint32_t isolated_board;
    instruction_callback service_board;
    const uint32_t *live_pads;
    uint32_t party_idle;
    struct board *board;
};

/* The Qt pipe reader and the emulation thread can run concurrently.
 * Publish all three physical levels in one operation, including release. */
PIX_EXPORT void pix_set_live_pads(uint32_t *pads, uint32_t levels)
{
    __atomic_store_n(pads, levels & 7, __ATOMIC_RELAXED);
}

/* The bit-band alias uses a four-byte word per GPIO bit. Ordinary GPIO
 * accesses share the same bytes. Only the three touch inputs override them. */
PIX_EXPORT uint64_t pix_gpio_read(void *cpu, uint64_t offset, unsigned size,
                                  struct instruction_gate *g)
{
    (void)size;
    uint32_t address = 0x40018000u + (uint32_t)(offset >> 5);
    uint8_t mask = (uint8_t)(1u << ((offset >> 2) & 7));
    uint8_t value = 0;
    if (address == 0x4001a000u && (mask & 7)) {
        value = (uint8_t)g->buttons;
        if (g->live_pads)
            value |= __atomic_load_n(g->live_pads, __ATOMIC_RELAXED);
        if (value & mask) ++g->touch_reads;
    } else {
        g->read_memory(cpu, address, &value, 1);
    }
    return !!(value & mask);
}

PIX_EXPORT void pix_gpio_write(void *cpu, uint64_t offset, unsigned size,
                                uint64_t bit, struct instruction_gate *g)
{
    (void)size;
    uint32_t address = 0x40018000u + (uint32_t)(offset >> 5);
    uint8_t mask = (uint8_t)(1u << ((offset >> 2) & 7));
    uint8_t value;
    if (g->read_memory(cpu, address, &value, 1)) return;
    value = (value & ~mask) | ((bit & 1) ? mask : 0);
    g->write_memory(cpu, address, &value, 1);
}

struct register_port {
    memory_writer write;
    int (*event)(unsigned, unsigned);
    uint32_t base, device, awaiting, selected, reading;
    struct instruction_gate *gate;
    int pc, lr;
    uint64_t display_passes;
};

PIX_EXPORT void pix_display_status(void *cpu, int access, uint64_t address, int size,
                                   int64_t ignored, struct register_port *port)
{
    (void)access;
    (void)ignored;
    if (size != 4) return;
    int status = port->event(0, 0);
    if (status >= 0) port->write(cpu, address, &status, 4);
}

/* Preserve the order of device callbacks, data and ACK updates. The
 * controller state is private to each bus, including repeated START. */
PIX_EXPORT void pix_i2c_write(void *cpu, int access, uint64_t address, int size,
                              int64_t value, struct register_port *port)
{
    (void)access;
    if (size != 4) return;
    uint32_t status;
    if (address == port->base) {
        if (value & 0x30) {
            if (port->event(0, 0) < 0) return;
            port->awaiting = !!(value & 0x20);
            port->selected = 0;
            status = port->awaiting ? 0x30 : 0x20;
        } else if ((value & 6) && port->selected && port->reading) {
            int data = port->event(1, 0);
            if (data < 0) return;
            port->write(cpu, port->base+12, &data, 4);
            status = 0x21;
        } else return;
    } else if (address == port->base+8) {
        unsigned byte = (unsigned)value & 255;
        if (port->awaiting) {
            port->awaiting = 0;
            port->selected = (byte >> 1) == port->device;
            port->reading = byte & 1;
            if (port->selected && port->event(port->reading ? 2 : 3, 0) < 0) return;
            status = port->selected ? 0x22 : 0x24;
        } else if (port->selected && !port->reading) {
            if (port->event(4, byte) < 0) return;
            status = 0x22;
        } else status = 0x24;
    } else return;
    port->write(cpu, port->base+4, &status, 4);
}

PIX_EXPORT void pix_i2c_read(void *cpu, int access, uint64_t address, int size,
                             int64_t ignored, struct instruction_gate *g)
{
    (void)access;
    (void)ignored;
    uint32_t value;
    if (size != 4 || g->read_memory(cpu, address, &value, 4)) return;
    if (value & 0x36u) {
        value &= ~0x36u;
        g->write_memory(cpu, address, &value, 4);
    }
}

PIX_EXPORT void pix_shutter_read(void *cpu, int access, uint64_t address, int size,
                                  int64_t ignored, struct instruction_gate *g)
{
    (void)access;
    (void)ignored;
    uint32_t value;
    if (address != 0x45000300u || (size != 2 && size != 4) ||
        g->read_memory(cpu, address, &value, 4)) return;
    value = (value & ~0x8000u) | ((g->buttons & 8) ? 0 : g->shutter_idle);
    g->write_memory(cpu, address, &value, 4);
}

/* A pending IRQ has already been checked at this instruction. None
 * of the batched loops can change masking or return from an exception.
 * The counter already includes the current instruction. A poll at the
 * very next instruction leaves zero additional steps to batch. */
static uint64_t batch_budget(const struct instruction_gate *g)
{
    if (g->force > 1 || g->executed >= g->deadline) return 0;
    uint64_t left = g->deadline - g->executed;
    if (g->poll_window) {
        uint64_t poll = (-g->executed) & 16383;
        if (poll < left) left = poll;
    }
    return left;
}

/* The clock switch waits first for blank to end and then for it to begin.
 * Each pass executes BL, a three-instruction veneer, four instructions
 * in the status reader, CMP and Bcc. At the LDR the live address and
 * status have already been sampled. An additional whole pass leaves the
 * same values, except for flags overwritten by CMP on the final pass. */
static uint64_t display_wait(void *cpu, struct instruction_gate *g, int pc_reg, int lr_reg, int status)
{
    if (!g || !g->fast_path || g->force || g->pending_status ||
        g->exception_active) return 0;
    uint32_t pc, lr;
    if (g->read_register(cpu, pc_reg, &pc) || pc != 0x100684a6 ||
        g->read_register(cpu, lr_reg, &lr) ||
        lr != ((status & 2) ? 0xd4f : 0xd57)) return 0;
    uint64_t available = batch_budget(g);
    if (available < 20) return 0;
    /* Recheck the live mapping, including the literal used to form R1. */
    static const uint16_t loops[] = {0xf008,0xfd0c,0x2800,0xd1fb,
                                     0xf008,0xfd08,0x2800,0xd0fb};
    static const uint16_t veneer[] = {0xf248,0x4ca5,0xf2c1,0x0c06,0x4760};
    static const uint16_t reader[] = {0x4902,0x6a08,0xf3c0,0x0040,0x4770,
                                      0,0x0094,0x4005};
    uint16_t bytes[8];
    if (g->read_memory(cpu, 0xd4a, bytes, sizeof loops) ||
        memcmp(bytes, loops, sizeof loops) ||
        g->read_memory(cpu, 0x9766, bytes, sizeof veneer) ||
        memcmp(bytes, veneer, sizeof veneer) ||
        g->read_memory(cpu, 0x100684a4, bytes, sizeof reader) ||
        memcmp(bytes, reader, sizeof reader)) return 0;
    uint64_t passes = available / 10 - 1;
    g->executed += passes * 10;
    return passes;
}

PIX_EXPORT void pix_display_poll(void *cpu, int access, uint64_t address, int size,
                                 int64_t ignored, struct register_port *port)
{
    (void)access;
    (void)ignored;
    if (size != 4) return;
    int status = port->event(0, 0);
    if (status < 0 || port->write(cpu, address, &status, 4)) return;
    if (address == 0x400500b4)
        port->display_passes += display_wait(cpu,port->gate,port->pc,port->lr,status);
}

/* The verified Pix image masks 32-bit pixel pairs in a seven-instruction
 * loop. Batch only independent external RAM accesses. Leave one entire
 * iteration to the CPU before any event so R2 and NZCV are overwritten
 * by the original instructions before they can be observed. */
static void mask_pixel_pairs(void *cpu, struct instruction_gate *g)
{
    uint32_t index, dst, mask, object, end, src;
    int r = g->r0;
    uint64_t left = batch_budget(g);
    if (left <= 14 ||
        g->read_register(cpu, r, &index) || g->read_register(cpu, r+6, &end) ||
        end > 65536 || index >= end || end-index < 3 ||
        g->read_register(cpu, r+1, &dst) || g->read_register(cpu, r+3, &mask) ||
        g->read_register(cpu, r+4, &object))
        return;
    if (!((object >= 0x30000000 && object <= 0x307ffff0) ||
          (object >= 0x18000000 && object <= 0x1800fff0)) ||
        g->read_memory(cpu, object+12, &src, 4))
        return;
    if (src < 0x30000000 || dst < 0x30000000 ||
        src > 0x30800000 - end*4 || dst > 0x30800000 - end*4 ||
        ((src | dst) & 3) || (dst < object+16 && dst+end*4 > object) ||
        (src != dst && src < dst+end*4 && dst < src+end*4))
        return;
    uint32_t words[512];
    uint64_t count = (left - 7) / 7;
    if (count > end-index-1) count = end-index-1;
    if (count > 512) count = 512;
    if (g->read_memory(cpu, src+index*4, words, count*4)) return;
    for (unsigned i = 0; i < count; ++i) words[i] &= mask;
    if (g->write_memory(cpu, dst+index*4, words, count*4)) return;
    index += (uint32_t)count;
    if (!g->write_register(cpu, r, &index)) g->executed += count*7;
}

struct interrupt_api {
    struct instruction_gate *gate;
    const struct exception_api *frame;
    void (*fallback)(uint32_t);
};

PIX_EXPORT
void pix_interrupt(void *cpu, uint32_t number, const struct interrupt_api *api)
{
    struct instruction_gate *gate = api->gate;
    uint32_t pc;
    if (gate->board && number == 2 && !gate->exception_active) {
        int result = pix_exception_entry(cpu, api->frame, 11);
        if (result == 1) gate->exception_active = 11;
        else api->fallback(result < 0 ? (uint32_t)result : number);
        return;
    }
    /* The native board owns display completion and all peripheral returns. */
    if (number == 8 && ((gate->board && gate->exception_active >= 16) || (gate->exception_active < 64 &&
        ((gate->native_returns | (3ull << 14)) & (1ull << gate->exception_active)))) &&
        !gate->read_register(cpu, api->frame->frame_regs[6], &pc) &&
        (pc == 0xfffffff8u || pc == 0xfffffffcu)) {
        int result = pix_exception_return(cpu, api->frame, pc == 0xfffffffcu);
        if (result == 1) {
            /* An isolated system IRQ has already been consumed. Keep
             * force set throughout the handler, including masked code.
             * Any intervening service, MMIO request or pending bit
             * invalidates this shortcut. */
            if (gate->pend_dispatch && gate->force == 1) {
                /* The next thread instruction still checks PRIMASK,
                 * FAULTMASK and BASEPRI before taking PendSV. */
                gate->highest_priority = gate->pend_priority;
            } else if (gate->sole_irq == gate->exception_active &&
                gate->force == 1 && !gate->pending_status)
                gate->force = 0;
            else if (gate->force)
                gate->force = 2;
            gate->sole_irq = 0;
            gate->exception_active = 0;
            return;
        }
        /* Never retry a partially completed register restore. */
        if (result < 0) {
            api->fallback((uint32_t)result);
            return;
        }
    }
    api->fallback(number);
}

PIX_EXPORT
void pix_icsr_write(void *cpu, int access, uint64_t address, int size,
                    int64_t value, struct instruction_gate *gate)
{
    (void)cpu;
    (void)access;
    if (size != 4 || address != 0xe000ed04) return;
    const uint32_t set = (1u << 28) | (1u << 26);
    uint32_t bits = (uint32_t)value;
    /* A sole SETPENDSV in thread mode or inside the only active system
     * exception cannot compete with another pending source. MMIO, timer
     * deadlines or input polling invalidate this before dispatch. */
    if (bits == (1u << 28) && gate->run && gate->run->pending &&
        !gate->pending_status && (!gate->force ||
        (gate->force == 1 && gate->exception_active &&
         gate->sole_irq == gate->exception_active))) {
        gate->pending_status = bits;
        gate->pend_dispatch = 1;
        gate->highest_priority = gate->pend_priority;
        gate->force = 1;
        return;
    }
    gate->pend_dispatch = 0;
    gate->pending_status &= ~((bits << 1) & set);
    gate->pending_status |= bits & set;
    gate->force = 2;
}

PIX_EXPORT
void pix_icsr_read(void *cpu, int access, uint64_t address, int size,
                   int64_t value, const struct instruction_gate *gate)
{
    (void)access;
    (void)value;
    if (size == 4) {
        const uint32_t status = gate->exception_active | gate->pending_status;
        gate->write_memory(cpu, address, &status, sizeof(status));
    }
}

PIX_EXPORT
int pix_interrupts_unmasked(void *cpu, const struct instruction_gate *gate)
{
    uint32_t value;
    if (!gate->read_register(cpu, gate->xpsr, &value) && (value & 0x1ff))
        return 0;
    if (!gate->read_register(cpu, gate->primask, &value) && value)
        return 0;
    if (!gate->read_register(cpu, gate->faultmask, &value) && value)
        return 0;
    if (!gate->read_register(cpu, gate->basepri, &value) &&
        value && gate->highest_priority >= value)
        return 0;
    return 1;
}

/* At the byte-loop head, the only live modified values are CRC and
 * index. Leave a scalar pass to generate R2, R6 and condition flags. */
static void crc_bytes(void *cpu, struct instruction_gate *g)
{
    uint64_t left = batch_budget(g);
    uint32_t crc, end, index, poly, src;
    int r = g->r0;
    if (left < 142 || g->read_register(cpu,r+1,&end) || end > 32767 ||
        g->read_register(cpu,r+3,&index) || index >= end || end-index < 2 ||
        g->read_register(cpu,r+5,&src) ||
        !((src >= 0x30000000 && src <= 0x30800000-end) ||
          (src >= 0x18000000 && src <= 0x18040000-end)) ||
        g->read_register(cpu,r,&crc) || g->read_register(cpu,r+4,&poly))
        return;
    uint8_t bytes[128];
    unsigned n = end-index-1;
    if (n > sizeof(bytes)) n = sizeof(bytes);
    if (g->read_memory(cpu,src+index,bytes,n)) return;
    uint64_t used = 0;
    for (unsigned i=0; i<n && used+142<=left; ++i) {
        crc ^= bytes[i];
        used += 63; /* three setup, eight seven-op bits, four loop ops */
        for (int bit=0; bit<8; ++bit) {
            unsigned carry = crc & 1;
            used += carry; /* extra branch following EOR */
            crc = (crc >> 1) ^ (carry ? poly : 0);
        }
        ++index;
    }
    g->write_register(cpu,r,&crc);
    g->write_register(cpu,r+3,&index);
    g->executed += used;
}

/* The verified firmware copies 64 words from SRAM to external RAM.
 * The last scalar pass restores R4 and flags, including at a deadline. */
static void copy_row(void *cpu, struct instruction_gate *g)
{
    uint64_t left = batch_budget(g);
    uint32_t dst, src, length, index, words[64];
    int r = g->r0;
    if (left < 10 || g->read_register(cpu, r+2, &length) || length != 256 ||
        g->read_register(cpu, r+3, &index) || index >= 63 ||
        g->read_register(cpu, r+1, &src) || src < 0x18000000 || src > 0x1803ff00 ||
        g->read_register(cpu, r, &dst) || dst < 0x30000000 || dst > 0x307fff00 ||
        ((src | dst) & 3)) return;
    unsigned n = 63 - index;
    if (n > left/5-1) n = (unsigned)(left/5-1);
    if (g->read_memory(cpu, src + 4*index, words, 4*n) ||
        g->write_memory(cpu, dst + 4*index, words, 4*n)) return;
    index += n;
    if (!g->write_register(cpu, r+3, &index)) g->executed += 5*n;
}

/* ITTT CS, two STMIA, SUBS, BCS. R1 is the length minus 32.
 * Keep a complete iteration for the CPU so the flags and IT state
 * at the next observable instruction match ordinary execution. */
static void fill_blocks(void *cpu, struct instruction_gate *g)
{
    uint64_t left = batch_budget(g);
    uint32_t dst, rest, flags, words[256];
    int r = g->r0;
    if (left < 10 || !g->run || !g->run->frame ||
        g->read_register(cpu, r+1, &rest) || rest < 32 || rest > 0x800000-32 ||
        g->read_register(cpu, r, &dst) || (dst & 3) ||
        !((dst >= 0x18000000 && dst <= 0x18040000-32 && rest <= 0x18040000-32-dst) ||
          (dst >= 0x30000000 && dst <= 0x30800000-32-rest)) ||
        g->read_register(cpu, g->xpsr, &flags) || !(flags & (1u << 29))) return;
    const int *regs = g->run->frame->frame_regs;
    for (unsigned i=0; i<4; ++i)
        if (g->read_register(cpu, regs[i+2], &words[i])) return;
    unsigned n = rest/32;
    if (n > 32) n = 32;
    if (n > left/5-1) n = (unsigned)(left/5-1);
    for (unsigned i=4; i<n*8; ++i) words[i] = words[i%4];
    if (g->write_memory(cpu, dst, words, n*32)) return;
    dst += n*32;
    rest -= n*32;
    g->write_register(cpu, r, &dst);
    g->write_register(cpu, r+1, &rest);
    g->executed += n*5;
}

static void palette_copy(void *cpu, struct instruction_gate *g, int attributes)
{
    uint64_t left = batch_budget(g);
    uint32_t src, dst, index, length;
    int r = g->r0;
    int sr = r + attributes, ix = r + 1 + attributes, dr = r + (attributes ? 0 : 2);
    unsigned limit = attributes ? 3072 : 8192;
    if (left < 10 || g->read_register(cpu, ix, &index) ||
        index > limit-4 || (index & 1) ||
        g->read_register(cpu, r+3, &length) || length != limit ||
        g->read_register(cpu, sr, &src) ||
        src != (attributes ? 0x1801002cu : 0x18010c2cu) + index ||
        g->read_register(cpu, dr, &dst) ||
        dst != (attributes ? 0x40056800u : 0x40054800u) + index)
        return;
    uint8_t bytes[2048];
    unsigned pairs = (length-index)/2-1;
    if (pairs > sizeof(bytes)/2) pairs = sizeof(bytes)/2;
    if (pairs > left/5-1) pairs = (unsigned)(left/5-1);
    if (g->read_memory(cpu, src, bytes, pairs*2) ||
        g->write_memory(cpu, dst, bytes, pairs*2)) return;
    src += pairs*2;
    dst += pairs*2;
    index += pairs*2;
    g->write_register(cpu, sr, &src);
    g->write_register(cpu, ix, &index);
    g->write_register(cpu, dr, &dst);
    g->executed += pairs*5;
}

/* Both timer scans branch straight to the index increment on a zero
 * word. Stop before any live entry, and leave the final iteration to
 * restore R0, the entry pointer and flags before the next event. */
static void empty_timers(void *cpu, struct instruction_gate *g, int wide)
{
    uint64_t left = batch_budget(g);
    uint32_t base, index;
    int reg = g->r0 + (wide ? 5 : 4);
    unsigned limit = wide ? 17 : 23;
    unsigned stride = wide ? 2 : 1;
    if (left < 21 || g->read_register(cpu, reg, &index) || index >= limit-2 ||
        g->read_register(cpu, g->r0 + (wide ? 6 : 7), &base) || (base & 3))
        return;
    if (!((base >= 0x18000000 && base <= 0x18040000-0xc10) ||
          (base >= 0x30000000 && base <= 0x30800000-0xc10))) return;
    unsigned count = limit - index - 1;
    if (count > left/7-1) count = (unsigned)(left/7-1);
    uint32_t values[32];
    uint32_t first = base + (wide ? 0xb84 : 0xaf0) + index*stride*4;
    if (g->read_memory(cpu, first, values, count*stride*4)) return;
    unsigned skipped = 0;
    while (skipped < count && !values[skipped*stride]) ++skipped;
    if (skipped) --skipped; /* scalar CMP before a possible live entry */
    if (!skipped) return;
    index += skipped;
    if (!g->write_register(cpu, reg, &index)) g->executed += skipped*7;
}

static void zero_blocks(void *cpu, struct instruction_gate *g)
{
    uint64_t left = batch_budget(g);
    uint32_t dst, length, value;
    int r = g->r0;
    if (left < 8 || g->read_register(cpu,r+2,&length) || length < 32 ||
        g->read_register(cpu,r+1,&dst) || (dst & 3) ||
        dst < 0x30000000 || dst >= 0x30800000 || length > 0x30800000-dst)
        return;
    for (int i=3;i<=6;++i)
        if (g->read_register(cpu,r+i,&value) || value) return;
    static const uint8_t zero[2048] = {0};
    unsigned blocks = length/16-1;
    if (blocks > sizeof(zero)/16) blocks = sizeof(zero)/16;
    if (blocks > left/4-1) blocks = (unsigned)(left/4-1);
    if (g->write_memory(cpu,dst,zero,blocks*16)) return;
    dst += blocks*16;
    length -= blocks*16;
    g->write_register(cpu,r+1,&dst);
    g->write_register(cpu,r+2,&length);
    g->executed += blocks*4;
}

/* FreeRTOS ready-list scan. Each empty nonzero priority performs
 * ADD, LDR, CMP, BEQ, CBZ, SUBS. Leave the final load and compare
 * to the guest to restore R2 and APSR before any possible event. */
static void ready_scan(void *cpu, struct instruction_gate *g)
{
    uint64_t left = batch_budget(g);
    uint32_t i, base, entries[31];
    int r = g->r0;
    if (left < 12 || g->force || g->read_register(cpu,r,&i) || i<2 || i>6 ||
        g->read_register(cpu,r+1,&base) ||
        base != (g->party_idle ? 0x3000e978u : 0x3000e770u) ||
        g->read_memory(cpu,base,entries,(5*i+1)*4)) return;
    unsigned skipped=0;
    while (i && !entries[5*i] && left>=12) {
        --i;
        left-=6;
        ++skipped;
    }
    if (skipped && !g->write_register(cpu,r,&i)) g->executed+=6*skipped;
}

/* Fold complete iterations only. The next CMP/SBC regenerate flags and
 * R12 before any observable edge. Count issued Thumb instructions,
 * including IT but excluding predicated instructions which did not run. */
static void divide_steps(void *cpu, struct instruction_gate *g, uint32_t pc)
{
    uint64_t left=batch_budget(g);
    uint32_t code[31], signature=0, v[10], hi=0, lo=0, product=0;
    int r=g->r0;
    if (g->force || left<31 || g->read_memory(cpu,pc,code,sizeof(code))) return;
    for (unsigned j=0;j<31;j++) signature=signature*31u+code[j];
    if (signature!=0x4a080437u) return;
    for (int j=0;j<10;j++)
        if (j!=6 && j!=7 && g->read_register(cpu,r+j,&v[j])) return;
    uint64_t a=((uint64_t)v[1]<<32)|v[0], d=((uint64_t)v[3]<<32)|v[2];
    uint64_t q=((uint64_t)v[8]<<32)|v[9], used=0;
    if (!d || !v[4] || v[5]!=(unsigned)(64-__builtin_clzll(d))) return;
    while (a>=d && left-used>=31) {
        int bits=64-__builtin_clzll(a);
        int shift=bits-(int)v[5]-16;
        uint64_t estimate=(uint32_t)((a<<(64-bits))>>32)/v[4];
        uint64_t part=shift<0 ? estimate>>-shift : estimate<<shift;
        unsigned cost=29+3*(bits>32)+2*(shift<0 || shift>=32)+!part;
        if (used+cost+2>left) break;
        if (!part) part=1;
        if (part>a/d) break;
        product=(uint32_t)(part*d);
        hi=part>>32; lo=(uint32_t)part;
        a-=part*d; q+=part;
        used+=cost;
    }
    if (!used) return;
    v[0]=(uint32_t)a; v[1]=a>>32; v[6]=hi; v[7]=product;
    v[8]=q>>32; v[9]=(uint32_t)q;
    for (int j=0;j<10;j++)
        if (j<2 || j>=6) g->write_register(cpu,r+j,&v[j]);
    g->write_register(cpu,r+11,&lo);
    g->executed+=used;
}

/* Aligned word comparison. Leave one full scalar pass for R3/R4,
 * flags and the branch. Never read a peripheral or cross an edge. */
static void compare_steps(void *cpu, struct instruction_gate *g)
{
    uint64_t left=batch_budget(g);
    uint32_t a,b,n,x[64],y[64];
    int r=g->r0;
    static const uint16_t ops[]={0x2a04,0xd30d,0xc810,0xc908,0x1f12,0x429c,0xd0f8};
    uint16_t code[7];
    if (g->force || left<14 || g->read_register(cpu,r+2,&n) || n<8 ||
        g->read_register(cpu,r,&a) || g->read_register(cpu,r+1,&b) || ((a|b)&3) ||
        g->read_memory(cpu,0x7842,code,sizeof code) || memcmp(code,ops,sizeof code)) return;
    unsigned count=n/4;
    if (count>64) count=64;
    if (count>left/7) count=(unsigned)(left/7);
    for (int j=0;j<2;j++) {
        uint32_t addr=j?b:a;
        if (!((addr>=0x30000000 && addr<=0x30800000-count*4) ||
              (addr>=0x18000000 && addr<=0x18040000-count*4)) ||
            g->read_memory(cpu,addr,j?y:x,count*4)) return;
    }
    unsigned k=0;
    while (k+1<count && x[k]==y[k]) ++k;
    if (!k) return;
    a+=4*k; b+=4*k; n-=4*k;
    g->write_register(cpu,r,&a); g->write_register(cpu,r+1,&b);
    g->write_register(cpu,r+2,&n);
    g->executed+=7*k;
}

static void pix_irq_stop(void *cpu);
static void board_service(struct board *);
static void service_instruction(void *cpu, uint64_t address, struct instruction_gate *gate)
{
    const uint64_t before = gate->executed;
    /* A timer edge strictly before board, DMA and budget deadlines can
     * dispatch directly. The host still accounts for the edge and runs
     * every device tick before the first handler instruction. */
    if (before == gate->deadline && gate->isolated_tick && !gate->force &&
        !gate->exception_active && !gate->pending_status &&
        (!gate->poll_window || (before & 16383)) && gate->run && gate->run->pending) {
        gate->highest_priority = gate->tick_priority;
        if (pix_interrupts_unmasked(cpu, gate)) {
            gate->tick_taken = 1;
            gate->sole_irq = gate->run->vector = 15;
            gate->force = 1;
            pix_irq_stop(cpu);
            return;
        }
    }
    int service = gate->force == 2 || before >= gate->deadline ||
                  (gate->poll_window && (before & 16383) == 0);
    if (!service && gate->force == 1 && !gate->exception_active &&
        pix_interrupts_unmasked(cpu, gate)) {
        if (gate->pend_dispatch && gate->pending_status == (1u << 28)) {
            gate->pend_dispatch = 0;
            gate->sole_irq = gate->run->vector = 14;
            pix_irq_stop(cpu);
            return;
        }
        service = 1;
    }
    if (service) {
        gate->pend_dispatch = 0;
        gate->sole_irq = 0;
        /* A board-only edge cannot raise an interrupt by itself. Any
         * pending work, simultaneous timer or DMA edge uses full service. */
        if (gate->board) board_service(gate->board);
        else if (before == gate->deadline && gate->isolated_board && !gate->force &&
            !gate->pending_status && gate->service_board && gate->run && gate->run->pending)
            gate->service_board();
        else
            gate->service();
        if (gate->run && gate->run->vector) {
            if (pix_interrupts_unmasked(cpu, gate)) {
                pix_irq_stop(cpu);
                return;
            }
            gate->run->vector = 0;
            ++gate->executed;
        }
        // An interrupt or a stop leaves this instruction to the next dispatch.
        if (gate->executed == before)
            return;
    } else {
        ++gate->executed;
    }
    if (gate->board && address == (gate->party_idle ? 0x72f0u : 0x73d0u))
        divide_steps(cpu,gate,(uint32_t)address);
    if (gate->board && address == 0x7842) compare_steps(cpu,gate);
    if (gate->party_idle && address == 0x6258 && !gate->force &&
        gate->executed < gate->deadline) {
        /* Party's idle task has different FreeRTOS list addresses. */
        uint32_t deleted, ready;
        if (!gate->read_memory(cpu, 0x300012e8, &deleted, 4) && !deleted &&
            !gate->read_memory(cpu, 0x3000e978, &ready, 4) && ready == 1)
            gate->executed = gate->deadline;
    }
    if (gate->board && address == (gate->party_idle ? 0x600eu : 0x60eeu))
        ready_scan(cpu, gate);
    if (gate->party_idle && gate->board) {
        /* Party shares the Pix zero loop and relocates its CRC loop.
         * Check live bytes before batching. Both helpers reserve the
         * final scalar iteration and respect the next event/poll. */
        if ((address == 0x1fc || address == 0x10045b16) && !gate->force) {
            static const uint16_t clear[] = {0x3a10,0xbf28,0xc178,0xd8fb};
            static const uint16_t checksum[] = {
                0x5cea,0x4050,0x2200,0x07c6,0xd002,0xea84,0x0050,0xe000,
                0x0840,0x1c52,0xb212,0x2a08,0xdbf5,0x1c5b,0xb21b,0x428b,0xdbee};
            uint16_t live[sizeof checksum / sizeof *checksum];
            size_t bytes = address == 0x1fc ? sizeof clear : sizeof checksum;
            if (!gate->read_memory(cpu,address,live,bytes) &&
                !memcmp(live,address == 0x1fc ? clear : checksum,bytes)) {
                if (address == 0x1fc) zero_blocks(cpu,gate);
                else crc_bytes(cpu,gate);
            }
        }
        if (address == 0x1004ed88 || address == 0x1004ed6a)
            palette_copy(cpu, gate, address == 0x1004ed6a);
        else if (address == 0x7af2)
            fill_blocks(cpu, gate);
    }
    if (!gate->fast_path)
        return;
    /* Route the rare host callbacks through the existing code hook.
     * Party must never fall through to the Pix-specific helpers. */
    if (gate->board && (address==0x610 ||
        address==(gate->party_idle ? 0x10003be0u : 0x100036c6u) ||
        address==(gate->party_idle ? 0x10044a42u : 0x1003bf78u) ||
        (gate->party_idle && address==0x10047bd2))) {
        gate->fast_path(address);
        return;
    }
    if (gate->party_idle) return;
    if (address == 0x6338 && !gate->force && gate->executed < gate->deadline) {
        /* Advance the read-only idle loop to the next event when nothing is ready. */
        uint32_t deleted, ready;
        if (!gate->read_memory(cpu, 0x300011e4, &deleted, 4) && !deleted &&
            !gate->read_memory(cpu, 0x3000e770, &ready, 4) && ready == 1)
            gate->executed = gate->deadline;
    } else if (address == 0x10004798 || address == 0x1000481e) {
        empty_timers(cpu, gate, address == 0x1000481e);
    } else if (address == 0x10046104 || address == 0x100460e6) {
        palette_copy(cpu, gate, address == 0x100460e6);
    } else if (address == 0x1003d4fe) {
        copy_row(cpu, gate);
    } else if (address == 0x1003d036) {
        crc_bytes(cpu, gate);
    } else if (address == 0x7af2) {
        fill_blocks(cpu, gate);
    } else if (address == 0x1fc) {
        zero_blocks(cpu, gate);
    } else if (address == 0x10045d58) {
        mask_pixel_pairs(cpu, gate);
    } else if (address == 0x1003f09a) {
        gate->fast_path(address);
    }
}

PIX_EXPORT int pix_combined_hooks(void) { return 1; }

/* The usual case only advances the instruction counter. Keep register
 * saves and large copy buffers off this path. A slot match still
 * requires an exact PC match in service_instruction. */
static inline int pix_candidate_free(uint32_t address)
{
    /* The shifted bits separate helper addresses sharing a low byte.
     * Keep the slots distinct when adding a service PC. */
#define SLOT(a) (((a)^((a)>>7))&255)
#define ENTRY(a) [SLOT(a)]=(a)
    static const uint32_t candidates[256] = {
        ENTRY(0x100036c6), ENTRY(0x10003be0),
        ENTRY(0x1004545e), ENTRY(0x1004e0e2), ENTRY(0x1004dadc), ENTRY(0x610),
        ENTRY(0x1003bf78), ENTRY(0x10047bd2), ENTRY(0x73d0), ENTRY(0x72f0),
        ENTRY(0x7842), ENTRY(0x600e), ENTRY(0x60ee), ENTRY(0x1004ed88),
        ENTRY(0x1004ed6a), ENTRY(0x6338), ENTRY(0x10004798), ENTRY(0x1000481e),
        ENTRY(0x10046104), ENTRY(0x100460e6), ENTRY(0x1003d4fe), ENTRY(0x1003d036),
        ENTRY(0x1fc), ENTRY(0x10045b16), ENTRY(0x10045d58), ENTRY(0x1003f09a), ENTRY(0x7af2),
        ENTRY(0x738a), ENTRY(0x72aa), ENTRY(0x10044992), ENTRY(0x1004d616),
        ENTRY(0x330), ENTRY(0x358), ENTRY(0x6258), ENTRY(0x10044a42), ENTRY(0x10044e58),
    };
    return candidates[SLOT(address)] != address;
#undef ENTRY
#undef SLOT
}
static inline int pix_plain_instruction(const struct instruction_gate *gate,
                                        uint64_t address,uint64_t n)
{
    return n < gate->deadline && (!gate->poll_window || (n & 16383)) &&
        (!gate->force || (gate->force == 1 && gate->exception_active)) &&
        pix_candidate_free(address);
}

PIX_EXPORT
void pix_instruction_hook(void *cpu, uint64_t address, uint32_t size,
                          struct instruction_gate *gate)
{
    (void)size;
    const uint64_t n = gate->executed;
    if (pix_plain_instruction(gate,address,n)) {
        gate->executed = n + 1;
        return;
    }
    service_instruction(cpu, address, gate);
}

/* Separate hook so ordinary runs pay no profiling cost. Count issued
 * instructions separately from virtual cycles elided by existing helpers. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOUSER
#include <windows.h>
static uint64_t profile_ns(void) {
    LARGE_INTEGER t,f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (t.QuadPart/f.QuadPart)*1000000000ull+
        (t.QuadPart%f.QuadPart)*1000000000ull/f.QuadPart;
}
#else
#include <time.h>
static uint64_t profile_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000ull+t.tv_nsec;
}
#endif
struct pix_profile {
    struct instruction_gate *gate;
    uint64_t idle, helpers, other, vectors[80], pc[0x48000];
    uint64_t last_ns, prev_pc, prev_vector, vector_ns[80], pc_ns[0x48000], entries[80];
    uint64_t deadline_ns, deadline_calls, idle_deadline_ns, idle_deadline_calls;
};
PIX_EXPORT void pix_profile_hook_v2(void *cpu, uint64_t pc, uint32_t size,
                                 struct pix_profile *p)
{
    struct instruction_gate *g=p->gate;
    uint64_t start=g->executed;
    unsigned vector=g->exception_active;
    /* Instrumented scalar execution only. Charge the wall interval to
     * the previous PC, excluding time inside deadline hooks. Host scheduling can still contribute. */
    uint64_t now=profile_ns();
    if(p->last_ns) {
        uint64_t dt=now-p->last_ns, a=p->prev_pc;
        if(p->prev_vector<80) p->vector_ns[p->prev_vector]+=dt;
        if(a<0x10000) p->pc_ns[a/2]+=dt;
        else if(a>=0x10000000 && a<0x10080000)
            p->pc_ns[0x8000+(a-0x10000000)/2]+=dt;
    }
    if(vector<80 && (!p->last_ns || vector!=p->prev_vector)) ++p->entries[vector];
    p->last_ns=now; p->prev_pc=pc; p->prev_vector=vector;
    int due=start>=g->deadline;
    pix_instruction_hook(cpu,pc,size,g);
    if(due) {
        /* Include dispatches stopped before the instruction could issue.
         * Do not charge timer/device service to the next firmware opcode. */
        uint64_t end=profile_ns(), elapsed=end-now;
        p->deadline_ns+=elapsed;
        ++p->deadline_calls;
        if(pc==(g->party_idle ? 0x6204u : 0x62e4u)) {
            p->idle_deadline_ns+=elapsed;
            ++p->idle_deadline_calls;
        }
        p->last_ns=end;
    }
    if(g->executed<=start) return;
    if(vector<80) ++p->vectors[vector];
    if(pc<0x10000) ++p->pc[pc/2];
    else if(pc>=0x10000000 && pc<0x10080000)
        ++p->pc[0x8000+(pc-0x10000000)/2];
    else ++p->other;
    if(pc==0x6338 || pc==0x6258) p->idle+=g->executed-start-1;
    else p->helpers+=g->executed-start-1;
}

struct scanout_range {
    const uint8_t *live, *saved;
    size_t length;
};

/* The worker is stopped in the display interrupt. Compare the exact
 * sampled regions, including overlapping rows, without copying them. */
PIX_EXPORT int pix_scanout_unchanged(const struct scanout_range *ranges, size_t count)
{
    for (size_t i=0; i<count; ++i)
        if (memcmp(ranges[i].live, ranges[i].saved, ranges[i].length)) return 0;
    return 1;
}

/* Registers are read via the CPU, never by dereferencing guest addresses. */
PIX_EXPORT int pix_scanout_matches(void *cpu, struct instruction_gate *gate,
                                  const uint8_t *saved, const struct scanout_range *ranges,
                                  size_t count)
{
    uint8_t regs[61 * 4];
    if (gate->read_memory(cpu, 0x40050000u, regs, sizeof regs) ||
        memcmp(regs, saved, sizeof regs)) return 0;
    return pix_scanout_unchanged(ranges, count);
}

/* Keep enabled sprite descriptors in hardware order, including ties. */
PIX_EXPORT unsigned pix_active_sprites(const uint8_t *table, uint8_t *out)
{
    unsigned used = 0;
    for (unsigned i = 0; i < 256 * 8; i += 8) {
        if (table[i + 7] & 0x80) {
            memcpy(out + used, table + i, 8);
            used += 8;
        }
    }
    return used;
}

/* Convert one clipped indexed sprite to the compositor's RGB565 runs.
 * A visible pixel needs at most six bytes including a single-pixel header. */
static unsigned sprite_runs(uint8_t *out, const uint8_t *data,
                                    const uint8_t *palette, int x, int y,
                                    unsigned w, unsigned h, unsigned bits, unsigned attr,
                                    const int32_t *matrix, int scale)
{
    unsigned used = 0;
    for (int dy = y < 0 ? -y : 0; dy < (int)h * scale && y + dy < 128; ++dy) {
        unsigned length = 0, header = 0;
        for (int dx = x < 0 ? -x : 0; dx < (int)w * scale && x + dx < 128; ++dx) {
            unsigned sx = dx, sy = dy;
            if (matrix) {
                /* 8 fractional bits. Widen before adding signed reference offsets. */
                int64_t u = (int64_t)matrix[4] + matrix[0]*dx + matrix[1]*dy;
                int64_t v = (int64_t)matrix[5] + matrix[2]*dx + matrix[3]*dy;
                if (u < 0 || v < 0 || u >= w*256 || v >= h*256) {
                    length = 0;
                    continue;
                }
                sx = u >> 8;
                sy = v >> 8;
            }
            if (attr & 4) sx = w - 1 - sx;
            if (attr & 8) sy = h - 1 - sy;
            if (bits == 2 && w == 8) sy ^= 1;
            const uint8_t *row = data + sy * w * bits / 8;
            unsigned bit = sx * bits;
            unsigned index = (row[bit / 8] >> (bit & 7)) & ((1u << bits) - 1);
            unsigned color = palette[index * 2] | palette[index * 2 + 1] << 8;
            if (color & 0x8000) {
                length = 0;
                continue;
            }
            if (!length) {
                unsigned pos = (y + dy) * 128 + x + dx;
                header = used;
                out[used++] = pos;
                out[used++] = pos >> 8;
                out[used++] = 0;
                out[used++] = 0x80 | ((attr >> 8) & 0x40);
            }
            out[header + 2] = ++length;
            unsigned rgb = ((color & 0x7fe0) << 1) | ((color & 0x200) >> 4) | (color & 31);
            out[used++] = rgb;
            out[used++] = rgb >> 8;
        }
    }
    return used;
}

PIX_EXPORT unsigned pix_sprite_runs(uint8_t *out, const uint8_t *data,
                                    const uint8_t *palette, int x, int y,
                                    unsigned w, unsigned h, unsigned bits, unsigned attr)
{
    return sprite_runs(out, data, palette, x, y, w, h, bits, attr, NULL, 1);
}

PIX_EXPORT unsigned pix_affine_runs(uint8_t *out, const uint8_t *data,
                                    const uint8_t *palette, int x, int y,
                                    unsigned w, unsigned h, unsigned bits, unsigned attr,
                                    const int32_t *matrix, int scale)
{
    return sprite_runs(out, data, palette, x, y, w, h, bits, attr, matrix, scale);
}

/* Composite a complete panel in draw order. Each run contains an offset,
 * a length with blend/sprite flags, and little-endian RGB565 samples.
 * The hardware blends with the previous unblended layer. */
PIX_EXPORT int pix_compose(uint16_t *out, uint16_t *raw, uint8_t *sprite,
                           unsigned base, unsigned alpha, const uint8_t *runs, size_t size)
{
    const unsigned count = 128*128;
    if (alpha > 16) return 0;
    for (unsigned i=0; i<count; ++i) {
        out[i] = raw[i] = (uint16_t)base;
        sprite[i] = 0;
    }
    while (size) {
        if (size < 4) return 0;
        unsigned pos = runs[0] | runs[1]<<8;
        unsigned n = runs[2] | (runs[3]&63)<<8;
        int is_sprite = runs[3] >> 7;
        int blend = (runs[3]&64) && alpha < 16;
        runs += 4;
        size -= 4;
        if (pos+n > count || size < 2*n) return 0;
        for (unsigned i=0; i<n; ++i, ++pos) {
            unsigned top = runs[0] | runs[1]<<8;
            runs += 2;
            unsigned value = top;
            if (blend && !(is_sprite && sprite[pos])) {
                unsigned prev = raw[pos], inv = 16-alpha;
                unsigned rb = (top&0xf81f)*alpha + (prev&0xf81f)*inv;
                unsigned green = (top&0x07e0)*alpha + (prev&0x07e0)*inv;
                value = ((rb>>4)&0xf81f) | ((green>>4)&0x07e0);
            }
            out[pos] = (uint16_t)value;
            raw[pos] = (uint16_t)top;
            sprite[pos] = (uint8_t)is_sprite;
        }
        size -= 2*n;
    }
    return 1;
}

/* The PPU uses 1/16 increments and truncates each RGB565 channel. */
PIX_EXPORT void pix_brightness(uint16_t *pixels, unsigned control,
                               unsigned left, unsigned top, unsigned right, unsigned bottom)
{
    unsigned level = control & 31;
    if (!(control & 128) || !level) return;
    if (level > 16) level = 16;
    unsigned scale = 16-level, bias = control & 32 ? 0 : level;
    for (unsigned y=0; y<128; ++y) {
        for (unsigned x=0; x<128; ++x) {
            int inside = x>=left && x<right && y>=top && y<bottom;
            if (inside == !!(control & 64)) continue;
            unsigned p = pixels[y*128+x];
            unsigned rb = ((p & 0xf81f)*scale + 0xf81f*bias) >> 4;
            unsigned green = ((p & 0x07e0)*scale + 0x07e0*bias) >> 4;
            pixels[y*128+x] = (uint16_t)((rb & 0xf81f) | (green & 0x07e0));
        }
    }
}

/* Convert an entire RGB565 scanout without allocating a Python object per pixel.
 * Keep the same replicated low bits as lcd.expand_rgb565. */
PIX_EXPORT
void pix_rgb888(const uint16_t *src, uint8_t *dst, size_t count, int bgr)
{
    while (count--) {
        const uint16_t pixel = *src++;
        const unsigned r = pixel >> 11, g = (pixel >> 5) & 63, b = pixel & 31;
        dst[bgr ? 2 : 0] = (uint8_t)((r << 3) | (r >> 2));
        dst[1] = (uint8_t)((g << 2) | (g >> 4));
        dst[bgr ? 0 : 2] = (uint8_t)((b << 3) | (b >> 2));
        dst += 3;
    }
}
/* Scale a slice of the packed YUYV frame without changing chroma pairing. */
PIX_EXPORT int pix_scale_yuyv(const uint8_t *src, size_t length, uint8_t *dst,
                              unsigned sw, unsigned sh, unsigned w, unsigned h,
                              unsigned first, unsigned rows)
{
    if (!sw || !sh || !w || !h || (sw | w) & 1 ||
        sw > 4096 || sh > 4096 || w > 4096 || h > 4096 ||
        first >= h || rows > h - first || length < 2 * sw * sh)
        return 0;
    for (unsigned y = first; y < first + rows; ++y) {
        const uint8_t *line = src + (y * sh / h) * sw * 2;
        for (unsigned x = 0; x < w; x += 2) {
            unsigned a = x * sw / w, b = (x + 1) * sw / w;
            unsigned uv = (a & ~1u) * 2;
            *dst++ = line[a * 2];
            *dst++ = line[uv + 1];
            *dst++ = line[b * 2];
            *dst++ = line[uv + 3];
        }
    }
    return 1;
}

#include "pix_board.h"
#include "pix_jpeg.h"

#include "pix_cpu.h"

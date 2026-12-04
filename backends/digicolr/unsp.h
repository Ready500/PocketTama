// SPDX-License-Identifier: GPL-2.0-or-later
// CPU state adapted from Segher Boessenkool, Ryan Holtz and David Haywood.
#pragma once

#include <cstdint>

class Unsp
{
public:
    using Read = uint16_t (*)(void *, uint32_t);
    using Write = void (*)(void *, uint32_t, uint16_t);

    Unsp(void *bus, Read read, Write write);
    Unsp(const Unsp &) = delete;
    Unsp &operator=(const Unsp &) = delete;
    void reset(uint16_t vectorBase);
    unsigned step(uint16_t interruptLines = 0);
    uint32_t pc() const;
    bool stopped() const { return fault; }
    uint16_t opcode() const { return instruction; }
    uint32_t instructionAddress() const { return instructionPc; }

private:
    friend class Gpce4;
    enum { REG_SP, REG_R1, REG_R2, REG_R3, REG_R4, REG_BP, REG_SR, REG_PC };
    enum { REG_SR1, REG_SR2, REG_SR3, REG_SR4 };
	struct internal_unsp_state
	{
		uint32_t m_r[16];
		uint32_t m_secbank[4];
		uint32_t m_enable_irq;
		uint32_t m_enable_fiq;
		uint32_t m_fir_move;
		uint32_t m_fiq;
		uint32_t m_irq;
		uint32_t m_sb;
		uint32_t m_aq;
		uint32_t m_fra;
		uint32_t m_bnk;
		uint32_t m_ine;
		uint32_t m_pri;

		uint32_t m_divq_bit;
		uint32_t m_divq_dividend;
		uint32_t m_divq_divisor;
		uint32_t m_divq_a;

		int m_icount;
	};
    void execute_remaining(const uint16_t op);
    bool do_basic_alu_ops(const uint16_t &op0, uint32_t &lres, uint16_t &r0, uint16_t &r1, uint32_t &r2, bool update_flags);
    void execute_jumps(const uint16_t op);
    void execute_exxx_group(uint16_t op);
    void execute_fxxx_000_group(uint16_t op);
    void execute_fxxx_001_group(uint16_t op);
    void execute_fxxx_010_group(uint16_t op);
    void execute_fxxx_011_group(uint16_t op);
    void execute_fxxx_100_group(uint16_t op);
    void execute_divq();
    void execute_fxxx_101_group(uint16_t op);
    void execute_control_group(uint16_t op);
    void execute_fxxx_110_group(uint16_t op);
    void execute_muls_ss(const uint16_t rd, const uint16_t rs, const uint16_t size);
    void execute_fxxx_111_group(uint16_t op);
    void execute_fxxx_group(uint16_t op);
    void execute_extended_group(uint16_t op);
    void *bus;
    Read read;
    Write write;
    uint16_t vectorBase = 0;
    uint16_t instruction = 0;
    uint32_t instructionPc = 0;
    bool fault = false;
    internal_unsp_state state{};
    internal_unsp_state *const m_core = &state;
    static constexpr int m_iso = 20;

    uint16_t read16(uint32_t address) { return read(bus, address); }
    void write16(uint32_t address, uint16_t data) { write(bus, address, data); }
    void add_lpc(int32_t offset);
    void unimplemented_opcode(uint16_t, uint16_t = 0, uint16_t = 0) { fault = true; }
    void push(uint32_t value, uint32_t *reg);
    uint16_t pop(uint32_t *reg);
    void update_nz(uint32_t value);
    void update_nzsc(uint32_t value, uint16_t r0, uint16_t r1);
    uint16_t get_ds();
    void set_ds(uint16_t ds);
    uint16_t get_fr();
    void set_fr(uint16_t fr);
};

template <typename T> constexpr unsigned BIT(T value, unsigned bit)
{
    return (uint32_t(value) >> bit) & 1;
}

// Status flags and segmented address expressions adapted from Ryan Holtz
// under BSD-3-Clause. See THIRD_PARTY_NOTICES.md.
#define UNSP_LPC            (((m_core->m_r[REG_SR] & 0x3f) << 16) | m_core->m_r[REG_PC])
#define UNSP_LREG_I(reg)    (((m_core->m_r[REG_SR] << 6) & 0x3f0000) | m_core->m_r[reg])
#define UNSP_N  0x0200
#define UNSP_Z  0x0100
#define UNSP_S  0x0080
#define UNSP_C  0x0040
#define UNSP_N_SHIFT    9
#define UNSP_Z_SHIFT    8
#define UNSP_S_SHIFT    7
#define UNSP_C_SHIFT    6

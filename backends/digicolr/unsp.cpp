// SPDX-License-Identifier: GPL-2.0-or-later
// CPU helpers adapted from Segher Boessenkool, Ryan Holtz and David Haywood.
#include "unsp.h"

#include <algorithm>
#include <climits>

Unsp::Unsp(void *bus, Read read, Write write)
    : bus(bus), read(read), write(write)
{
}

void Unsp::reset(uint16_t base)
{
    state = {};
    vectorBase = base;
    instruction = 0;
    fault = false;
    state.m_r[REG_PC] = read16(base + 7);
    instructionPc = pc();
    state.m_fir_move = 1;
    state.m_pri = 8;
    state.m_divq_bit = UINT_MAX;
}

uint32_t Unsp::pc() const
{
    return UNSP_LPC;
}

void Unsp::add_lpc(int32_t offset)
{
    const uint32_t address = pc() + offset;
    state.m_r[REG_PC] = uint16_t(address);
    state.m_r[REG_SR] = (state.m_r[REG_SR] & 0xffc0) | ((address >> 16) & 0x3f);
}

unsigned Unsp::step(uint16_t lines)
{
    if (fault)
        return 0;

    state.m_icount = 0;
    if ((lines & 1) && state.m_enable_fiq && !state.m_fiq) {
        push(state.m_r[REG_PC], &state.m_r[REG_SP]);
        push(state.m_r[REG_SR], &state.m_r[REG_SP]);
        state.m_r[REG_PC] = read16(vectorBase + 6);
        state.m_r[REG_SR] = 0;
        state.m_fiq = 1;
    } else if (lines && state.m_enable_irq && (state.m_ine || !state.m_irq)) {
        for (unsigned line = 0; line < 8 && line < state.m_pri; ++line) {
            if (!(lines & (2u << line)))
                continue;
            push(state.m_r[REG_PC], &state.m_r[REG_SP]);
            push(state.m_r[REG_SR], &state.m_r[REG_SP]);
            if (state.m_ine) {
                push(get_fr(), &state.m_r[REG_SP]);
                state.m_pri = line;
            }
            state.m_r[REG_PC] = read16(vectorBase + 8 + line);
            state.m_r[REG_SR] = 0;
            state.m_irq = 1;
            break;
        }
    }

    instructionPc = pc();
    instruction = read16(instructionPc);
    add_lpc(1);
    const unsigned group = instruction >> 12;
    if (group == 15)
        execute_fxxx_group(instruction);
    else if ((instruction & 0x0f80) == 0x0e00)
        execute_jumps(instruction);
    else if (group == 14)
        execute_exxx_group(instruction);
    else
        execute_remaining(instruction);
    return unsigned(std::max(1, -state.m_icount));
}
void Unsp::update_nzsc(uint32_t value, uint16_t r0, uint16_t r1)
{
	m_core->m_r[REG_SR] &= ~(UNSP_N | UNSP_Z | UNSP_S | UNSP_C);
	if (BIT(value, 16) != BIT((r0 ^ r1), 15))
		m_core->m_r[REG_SR] |= UNSP_S;
	if (BIT(value, 15))
		m_core->m_r[REG_SR] |= UNSP_N;
	if((uint16_t)value == 0)
		m_core->m_r[REG_SR] |= UNSP_Z;
	if (BIT(value, 16))
		m_core->m_r[REG_SR] |= UNSP_C;
}

void Unsp::update_nz(uint32_t value)
{
	m_core->m_r[REG_SR] &= ~(UNSP_N | UNSP_Z);
	if(value & 0x8000)
		m_core->m_r[REG_SR] |= UNSP_N;
	if((uint16_t)value == 0)
		m_core->m_r[REG_SR] |= UNSP_Z;
}

void Unsp::push(uint32_t value, uint32_t *reg)
{
	write16(*reg, (uint16_t)value);
	*reg = (uint16_t)(*reg - 1);
}

uint16_t Unsp::pop(uint32_t *reg)
{
	*reg = (uint16_t)(*reg + 1);
	return (uint16_t)read16(*reg);
}

uint16_t Unsp::get_ds()
{
	return (m_core->m_r[REG_SR] >> 10) & 0x3f;
}

void Unsp::set_ds(uint16_t ds)
{
	m_core->m_r[REG_SR] &= 0x03ff;
	m_core->m_r[REG_SR] |= (ds & 0x3f) << 10;
}

void Unsp::set_fr(uint16_t fr)
{
	m_core->m_aq = BIT(fr, 14);
	const uint32_t old_bank = m_core->m_bnk;
	m_core->m_bnk = BIT(fr, 13);
	if (m_core->m_bnk != old_bank)
	{
		std::swap<uint32_t>(m_core->m_r[REG_R1], m_core->m_secbank[REG_SR1]);
		std::swap<uint32_t>(m_core->m_r[REG_R2], m_core->m_secbank[REG_SR2]);
		std::swap<uint32_t>(m_core->m_r[REG_R3], m_core->m_secbank[REG_SR3]);
		std::swap<uint32_t>(m_core->m_r[REG_R4], m_core->m_secbank[REG_SR4]);
	}
	m_core->m_fra = BIT(fr, 12);
	m_core->m_fir_move = BIT(fr, 11);
	m_core->m_sb = (fr >> 7) & 0xf;
	m_core->m_enable_fiq = BIT(fr, 6);
	m_core->m_enable_irq = BIT(fr, 5);
	m_core->m_ine = BIT(fr, 4);
	m_core->m_pri = fr & 0xf;
}

uint16_t Unsp::get_fr()
{
	uint16_t fr = m_core->m_aq << 14;
	fr |= m_core->m_bnk << 13;
	fr |= m_core->m_fra << 12;
	fr |= m_core->m_fir_move << 11;
	fr |= m_core->m_sb << 7;
	fr |= m_core->m_enable_fiq << 6;
	fr |= m_core->m_enable_irq << 5;
	fr |= m_core->m_ine << 4;
	fr |= m_core->m_pri;
	return fr;
}

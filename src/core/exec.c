#include "avrcore/atmega328p.h"
#include "avrcore/avr.h"
#include "avrcore/decode.h"
#include "avrcore/flags.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "internal.h"

#define PC_MASK (AVR_FLASH_WORDS - 1u)

static void push8(avr_t *a, uint8_t value)
{
    if (a->sp < AVR_SRAM_BASE) {
        a->warnings.stack_overflow++;
    }
    avr_mem_write8(a, a->sp, value);
    a->sp--;
}

static uint8_t pop8(avr_t *a)
{
    a->sp++;
    return avr_mem_read8(a, a->sp);
}

static void set_pc(avr_t *a, uint32_t word_addr)
{
    if (word_addr >= AVR_FLASH_WORDS) {
        a->warnings.pc_wrapped++;
    }
    a->pc = (uint16_t)(word_addr & PC_MASK);
}

static uint8_t flash_byte(const avr_t *a, uint16_t byte_addr)
{
    const uint16_t word = a->flash[(byte_addr >> 1) & PC_MASK];
    return (byte_addr & 1u) ? (uint8_t)(word >> 8) : (uint8_t)(word & 0xFFu);
}

// Skipping a 32-bit instruction costs a cycle more than skipping a 16-bit
// one, so we have to decode the next word to know how far to jump.
static void do_skip(avr_t *a, uint8_t *cycles)
{
    avr_insn_t next;

    (void)avr_decode(a->flash[a->pc], 0u, &next);
    set_pc(a, (uint32_t)a->pc + next.words);
    *cycles = (uint8_t)(*cycles + next.words);
}

static uint16_t reg_pair(const avr_t *a, uint8_t d)
{
    return (uint16_t)(((uint16_t)a->r[d + 1u] << 8) | a->r[d]);
}

static void set_reg_pair(avr_t *a, uint8_t d, uint16_t value)
{
    a->r[d]      = (uint8_t)(value & 0xFFu);
    a->r[d + 1u] = (uint8_t)(value >> 8);
}

static void mul_store(avr_t *a, uint16_t result, bool carry)
{
    a->r[0] = (uint8_t)(result & 0xFFu);
    a->r[1] = (uint8_t)(result >> 8);
    avr_flags_mul(a, result, carry);
}

static avr_result_t execute(avr_t *a, const avr_insn_t *in, uint8_t *cycles)
{
    switch (in->opcode) {
    case AVR_OP_ADD: {
        const uint8_t rd = a->r[in->d], rr = a->r[in->r];
        const uint8_t res = (uint8_t)(rd + rr);
        a->r[in->d] = res;
        avr_flags_add8(a, rd, rr, res);
        break;
    }
    case AVR_OP_ADC: {
        const uint8_t rd = a->r[in->d], rr = a->r[in->r];
        const uint8_t res = (uint8_t)(rd + rr + (avr_sreg_get_c(a) ? 1u : 0u));
        a->r[in->d] = res;
        avr_flags_add8(a, rd, rr, res);
        break;
    }
    case AVR_OP_SUB: {
        const uint8_t rd = a->r[in->d], rr = a->r[in->r];
        const uint8_t res = (uint8_t)(rd - rr);
        a->r[in->d] = res;
        avr_flags_sub8(a, rd, rr, res);
        break;
    }
    case AVR_OP_SUBI: {
        const uint8_t rd = a->r[in->d];
        const uint8_t res = (uint8_t)(rd - in->K);
        a->r[in->d] = res;
        avr_flags_sub8(a, rd, in->K, res);
        break;
    }
    case AVR_OP_SBC: {
        const uint8_t rd = a->r[in->d], rr = a->r[in->r];
        const uint8_t res = (uint8_t)(rd - rr - (avr_sreg_get_c(a) ? 1u : 0u));
        a->r[in->d] = res;
        avr_flags_sbc8(a, rd, rr, res);
        break;
    }
    case AVR_OP_SBCI: {
        const uint8_t rd = a->r[in->d];
        const uint8_t res = (uint8_t)(rd - in->K - (avr_sreg_get_c(a) ? 1u : 0u));
        a->r[in->d] = res;
        avr_flags_sbc8(a, rd, in->K, res);
        break;
    }
    case AVR_OP_CP: {
        const uint8_t rd = a->r[in->d], rr = a->r[in->r];
        avr_flags_sub8(a, rd, rr, (uint8_t)(rd - rr));
        break;
    }
    case AVR_OP_CPC: {
        const uint8_t rd = a->r[in->d], rr = a->r[in->r];
        avr_flags_sbc8(a, rd, rr, (uint8_t)(rd - rr - (avr_sreg_get_c(a) ? 1u : 0u)));
        break;
    }
    case AVR_OP_CPI: {
        const uint8_t rd = a->r[in->d];
        avr_flags_sub8(a, rd, in->K, (uint8_t)(rd - in->K));
        break;
    }
    case AVR_OP_ADIW: {
        const uint16_t before = reg_pair(a, in->d);
        const uint16_t res = (uint16_t)(before + in->K);
        set_reg_pair(a, in->d, res);
        avr_flags_adiw(a, before, res);
        break;
    }
    case AVR_OP_SBIW: {
        const uint16_t before = reg_pair(a, in->d);
        const uint16_t res = (uint16_t)(before - in->K);
        set_reg_pair(a, in->d, res);
        avr_flags_sbiw(a, before, res);
        break;
    }
    case AVR_OP_AND: {
        const uint8_t res = (uint8_t)(a->r[in->d] & a->r[in->r]);
        a->r[in->d] = res;
        avr_flags_logic8(a, res);
        break;
    }
    case AVR_OP_ANDI: {
        const uint8_t res = (uint8_t)(a->r[in->d] & in->K);
        a->r[in->d] = res;
        avr_flags_logic8(a, res);
        break;
    }
    case AVR_OP_OR: {
        const uint8_t res = (uint8_t)(a->r[in->d] | a->r[in->r]);
        a->r[in->d] = res;
        avr_flags_logic8(a, res);
        break;
    }
    case AVR_OP_ORI: {
        const uint8_t res = (uint8_t)(a->r[in->d] | in->K);
        a->r[in->d] = res;
        avr_flags_logic8(a, res);
        break;
    }
    case AVR_OP_EOR: {
        const uint8_t res = (uint8_t)(a->r[in->d] ^ a->r[in->r]);
        a->r[in->d] = res;
        avr_flags_logic8(a, res);
        break;
    }
    case AVR_OP_COM: {
        const uint8_t res = (uint8_t)(~a->r[in->d]);
        a->r[in->d] = res;
        avr_flags_com(a, res);
        break;
    }
    case AVR_OP_NEG: {
        const uint8_t rd = a->r[in->d];
        const uint8_t res = (uint8_t)(0u - rd);
        a->r[in->d] = res;
        avr_flags_neg(a, rd, res);
        break;
    }
    case AVR_OP_INC: {
        const uint8_t res = (uint8_t)(a->r[in->d] + 1u);
        a->r[in->d] = res;
        avr_flags_inc(a, res);
        break;
    }
    case AVR_OP_DEC: {
        const uint8_t res = (uint8_t)(a->r[in->d] - 1u);
        a->r[in->d] = res;
        avr_flags_dec(a, res);
        break;
    }
    case AVR_OP_MUL: {
        const uint16_t res = (uint16_t)((uint16_t)a->r[in->d] * (uint16_t)a->r[in->r]);
        mul_store(a, res, (res & 0x8000u) != 0u);
        break;
    }
    case AVR_OP_MULS: {
        const int32_t p = (int32_t)(int8_t)a->r[in->d] * (int32_t)(int8_t)a->r[in->r];
        const uint16_t res = (uint16_t)p;
        mul_store(a, res, (res & 0x8000u) != 0u);
        break;
    }
    case AVR_OP_MULSU: {
        const int32_t p = (int32_t)(int8_t)a->r[in->d] * (int32_t)a->r[in->r];
        const uint16_t res = (uint16_t)p;
        mul_store(a, res, (res & 0x8000u) != 0u);
        break;
    }
    case AVR_OP_FMUL: {
        const uint32_t p = (uint32_t)a->r[in->d] * (uint32_t)a->r[in->r];
        mul_store(a, (uint16_t)(p << 1), (p & 0x8000u) != 0u);
        break;
    }
    case AVR_OP_FMULS: {
        const int32_t p = (int32_t)(int8_t)a->r[in->d] * (int32_t)(int8_t)a->r[in->r];
        mul_store(a, (uint16_t)((uint32_t)p << 1), (((uint32_t)p >> 15) & 1u) != 0u);
        break;
    }
    case AVR_OP_FMULSU: {
        const int32_t p = (int32_t)(int8_t)a->r[in->d] * (int32_t)a->r[in->r];
        mul_store(a, (uint16_t)((uint32_t)p << 1), (((uint32_t)p >> 15) & 1u) != 0u);
        break;
    }

    case AVR_OP_LSR: {
        const uint8_t rd = a->r[in->d];
        const uint8_t res = (uint8_t)(rd >> 1);
        a->r[in->d] = res;
        avr_flags_shift_right(a, res, (rd & 1u) != 0u);
        break;
    }
    case AVR_OP_ROR: {
        const uint8_t rd = a->r[in->d];
        const uint8_t res = (uint8_t)((rd >> 1) | (avr_sreg_get_c(a) ? 0x80u : 0u));
        a->r[in->d] = res;
        avr_flags_shift_right(a, res, (rd & 1u) != 0u);
        break;
    }
    case AVR_OP_ASR: {
        const uint8_t rd = a->r[in->d];
        const uint8_t res = (uint8_t)((rd >> 1) | (rd & 0x80u));
        a->r[in->d] = res;
        avr_flags_shift_right(a, res, (rd & 1u) != 0u);
        break;
    }
    case AVR_OP_SWAP: {
        const uint8_t rd = a->r[in->d];
        a->r[in->d] = (uint8_t)((rd >> 4) | (uint8_t)(rd << 4));
        break;
    }

    case AVR_OP_MOV:
        a->r[in->d] = a->r[in->r];
        break;
    case AVR_OP_MOVW:
        set_reg_pair(a, in->d, reg_pair(a, in->r));
        break;
    case AVR_OP_LDI:
        a->r[in->d] = in->K;
        break;

    case AVR_OP_LDS:
        a->r[in->d] = avr_mem_read8(a, (uint16_t)in->k);
        break;
    case AVR_OP_STS:
        avr_mem_write8(a, (uint16_t)in->k, a->r[in->r]);
        break;

    case AVR_OP_LD_X:
        a->r[in->d] = avr_mem_read8(a, avr_get_x(a));
        break;
    case AVR_OP_LD_X_INC: {
        const uint16_t x = avr_get_x(a);
        a->r[in->d] = avr_mem_read8(a, x);
        avr_set_x(a, (uint16_t)(x + 1u));
        break;
    }
    case AVR_OP_LD_X_DEC: {
        const uint16_t x = (uint16_t)(avr_get_x(a) - 1u);
        avr_set_x(a, x);
        a->r[in->d] = avr_mem_read8(a, x);
        break;
    }
    case AVR_OP_LD_Y_INC: {
        const uint16_t y = avr_get_y(a);
        a->r[in->d] = avr_mem_read8(a, y);
        avr_set_y(a, (uint16_t)(y + 1u));
        break;
    }
    case AVR_OP_LD_Y_DEC: {
        const uint16_t y = (uint16_t)(avr_get_y(a) - 1u);
        avr_set_y(a, y);
        a->r[in->d] = avr_mem_read8(a, y);
        break;
    }
    case AVR_OP_LDD_Y:
        a->r[in->d] = avr_mem_read8(a, (uint16_t)(avr_get_y(a) + in->q));
        break;
    case AVR_OP_LD_Z_INC: {
        const uint16_t z = avr_get_z(a);
        a->r[in->d] = avr_mem_read8(a, z);
        avr_set_z(a, (uint16_t)(z + 1u));
        break;
    }
    case AVR_OP_LD_Z_DEC: {
        const uint16_t z = (uint16_t)(avr_get_z(a) - 1u);
        avr_set_z(a, z);
        a->r[in->d] = avr_mem_read8(a, z);
        break;
    }
    case AVR_OP_LDD_Z:
        a->r[in->d] = avr_mem_read8(a, (uint16_t)(avr_get_z(a) + in->q));
        break;

    case AVR_OP_ST_X:
        avr_mem_write8(a, avr_get_x(a), a->r[in->r]);
        break;
    case AVR_OP_ST_X_INC: {
        const uint16_t x = avr_get_x(a);
        avr_mem_write8(a, x, a->r[in->r]);
        avr_set_x(a, (uint16_t)(x + 1u));
        break;
    }
    case AVR_OP_ST_X_DEC: {
        const uint16_t x = (uint16_t)(avr_get_x(a) - 1u);
        avr_set_x(a, x);
        avr_mem_write8(a, x, a->r[in->r]);
        break;
    }
    case AVR_OP_ST_Y_INC: {
        const uint16_t y = avr_get_y(a);
        avr_mem_write8(a, y, a->r[in->r]);
        avr_set_y(a, (uint16_t)(y + 1u));
        break;
    }
    case AVR_OP_ST_Y_DEC: {
        const uint16_t y = (uint16_t)(avr_get_y(a) - 1u);
        avr_set_y(a, y);
        avr_mem_write8(a, y, a->r[in->r]);
        break;
    }
    case AVR_OP_STD_Y:
        avr_mem_write8(a, (uint16_t)(avr_get_y(a) + in->q), a->r[in->r]);
        break;
    case AVR_OP_ST_Z_INC: {
        const uint16_t z = avr_get_z(a);
        avr_mem_write8(a, z, a->r[in->r]);
        avr_set_z(a, (uint16_t)(z + 1u));
        break;
    }
    case AVR_OP_ST_Z_DEC: {
        const uint16_t z = (uint16_t)(avr_get_z(a) - 1u);
        avr_set_z(a, z);
        avr_mem_write8(a, z, a->r[in->r]);
        break;
    }
    case AVR_OP_STD_Z:
        avr_mem_write8(a, (uint16_t)(avr_get_z(a) + in->q), a->r[in->r]);
        break;

    case AVR_OP_LPM:
        a->r[0] = flash_byte(a, avr_get_z(a));
        break;
    case AVR_OP_LPM_Z:
        a->r[in->d] = flash_byte(a, avr_get_z(a));
        break;
    case AVR_OP_LPM_Z_INC: {
        const uint16_t z = avr_get_z(a);
        a->r[in->d] = flash_byte(a, z);
        avr_set_z(a, (uint16_t)(z + 1u));
        break;
    }
    case AVR_OP_SPM:
        // Self-programming needs the boot loader section (27), which isn't
        // modelled. Count it so the host can say something.
        a->warnings.unsupported++;
        break;

    case AVR_OP_IN:
        a->r[in->d] = avr_mem_read8(a, AVR_IO_TO_DATA(in->A));
        break;
    case AVR_OP_OUT:
        avr_mem_write8(a, AVR_IO_TO_DATA(in->A), a->r[in->r]);
        break;
    case AVR_OP_PUSH:
        push8(a, a->r[in->r]);
        break;
    case AVR_OP_POP:
        a->r[in->d] = pop8(a);
        break;

    case AVR_OP_SBI: {
        const uint16_t addr = AVR_IO_TO_DATA(in->A);
        avr_mem_write8(a, addr, (uint8_t)(avr_mem_read8(a, addr) | (uint8_t)(1u << in->b)));
        break;
    }
    case AVR_OP_CBI: {
        const uint16_t addr = AVR_IO_TO_DATA(in->A);
        avr_mem_write8(a, addr, (uint8_t)(avr_mem_read8(a, addr) & (uint8_t)~(1u << in->b)));
        break;
    }
    case AVR_OP_BSET:
        avr_sreg_set(a, (avr_sreg_bit_t)in->s, true);
        break;
    case AVR_OP_BCLR:
        avr_sreg_set(a, (avr_sreg_bit_t)in->s, false);
        break;
    case AVR_OP_BST:
        avr_sreg_set_t(a, avr_bit(a->r[in->d], in->b));
        break;
    case AVR_OP_BLD: {
        const uint8_t mask = (uint8_t)(1u << in->b);
        a->r[in->d] = avr_sreg_get_t(a) ? (uint8_t)(a->r[in->d] | mask)
                                        : (uint8_t)(a->r[in->d] & (uint8_t)~mask);
        break;
    }

    case AVR_OP_RJMP:
        set_pc(a, (uint32_t)((int32_t)a->pc + in->k) & PC_MASK);
        break;
    case AVR_OP_IJMP:
        set_pc(a, avr_get_z(a));
        break;
    case AVR_OP_JMP:
        if ((uint32_t)in->k >= AVR_FLASH_WORDS) {
            a->halted = true;
            return AVR_ERR_BAD_ADDRESS;
        }
        set_pc(a, (uint32_t)in->k);
        break;
    case AVR_OP_RCALL:
        push8(a, (uint8_t)(a->pc & 0xFFu));
        push8(a, (uint8_t)(a->pc >> 8));
        set_pc(a, (uint32_t)((int32_t)a->pc + in->k) & PC_MASK);
        break;
    case AVR_OP_ICALL:
        push8(a, (uint8_t)(a->pc & 0xFFu));
        push8(a, (uint8_t)(a->pc >> 8));
        set_pc(a, avr_get_z(a));
        break;
    case AVR_OP_CALL:
        if ((uint32_t)in->k >= AVR_FLASH_WORDS) {
            a->halted = true;
            return AVR_ERR_BAD_ADDRESS;
        }
        push8(a, (uint8_t)(a->pc & 0xFFu));
        push8(a, (uint8_t)(a->pc >> 8));
        set_pc(a, (uint32_t)in->k);
        break;
    case AVR_OP_RET: {
        const uint8_t hi = pop8(a);
        const uint8_t lo = pop8(a);
        set_pc(a, (uint32_t)(((uint16_t)hi << 8) | lo));
        break;
    }
    case AVR_OP_RETI: {
        const uint8_t hi = pop8(a);
        const uint8_t lo = pop8(a);
        set_pc(a, (uint32_t)(((uint16_t)hi << 8) | lo));
        avr_sreg_set_i(a, true);
        break;
    }

    case AVR_OP_BRBS:
        if (avr_sreg_get(a, (avr_sreg_bit_t)in->s)) {
            set_pc(a, (uint32_t)((int32_t)a->pc + in->k) & PC_MASK);
            (*cycles)++;
        }
        break;
    case AVR_OP_BRBC:
        if (!avr_sreg_get(a, (avr_sreg_bit_t)in->s)) {
            set_pc(a, (uint32_t)((int32_t)a->pc + in->k) & PC_MASK);
            (*cycles)++;
        }
        break;

    case AVR_OP_CPSE:
        if (a->r[in->d] == a->r[in->r]) {
            do_skip(a, cycles);
        }
        break;
    case AVR_OP_SBRC:
        if (!avr_bit(a->r[in->r], in->b)) {
            do_skip(a, cycles);
        }
        break;
    case AVR_OP_SBRS:
        if (avr_bit(a->r[in->r], in->b)) {
            do_skip(a, cycles);
        }
        break;
    case AVR_OP_SBIC:
        if (!avr_bit(avr_mem_read8(a, AVR_IO_TO_DATA(in->A)), in->b)) {
            do_skip(a, cycles);
        }
        break;
    case AVR_OP_SBIS:
        if (avr_bit(avr_mem_read8(a, AVR_IO_TO_DATA(in->A)), in->b)) {
            do_skip(a, cycles);
        }
        break;

    case AVR_OP_NOP:
        break;
    case AVR_OP_SLEEP:
        // Without SE set this is just a nop (10.11.1).
        if ((avr_mem_read8(a, AVR_REG_SMCR) & 1u) != 0u) {
            a->sleeping = true;
        }
        break;
    case AVR_OP_WDR:
        break;
    case AVR_OP_BREAK:
        // Real hardware treats this as a nop unless on-chip debug is enabled.
        // The flag is here so a front end can still notice it.
        a->break_hit = true;
        break;

    case AVR_OP_INVALID:
    default:
        a->warnings.illegal_opcode++;
        a->halted = true;
        return AVR_ERR_ILLEGAL_OPCODE;
    }

    return AVR_OK;
}

avr_result_t avr_step(avr_t *a, uint8_t *cycles_out)
{
    avr_insn_t   in;
    avr_result_t res;
    uint8_t      cycles;
    uint16_t     w1, w2;
    bool         i_before;

    if (a == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    if (a->halted) {
        return AVR_ERR_HALTED;
    }

    if (a->stall_cycles > 0u) {
        cycles = a->stall_cycles;
        a->stall_cycles = 0u;
        a->cycles += cycles;
        avr_peripherals_tick(a, cycles);
        if (cycles_out != NULL) { *cycles_out = cycles; }
        return AVR_OK;
    }

    if (a->irq_inhibit) {
        a->irq_inhibit = false;
    } else {
        const avr_irq_t pending = avr_irq_pending(a);
        if (pending != AVR_IRQ_COUNT) {
            a->sleeping = false;
            if (avr_sreg_get_i(a)) {
                cycles = avr_irq_enter(a, pending);
                a->cycles += cycles;
                avr_peripherals_tick(a, cycles);
                if (cycles_out != NULL) { *cycles_out = cycles; }
                return AVR_OK;
            }
        }
    }

    if (a->sleeping) {
        a->cycles += 1u;
        avr_peripherals_tick(a, 1u);
        if (cycles_out != NULL) { *cycles_out = 1u; }
        return AVR_OK;
    }

    w1 = a->flash[a->pc];
    w2 = a->flash[(a->pc + 1u) & PC_MASK];

    res = avr_decode(w1, w2, &in);
    if (res != AVR_OK) {
        a->warnings.illegal_opcode++;
        a->halted = true;
        return res;
    }

    i_before = avr_sreg_get_i(a);
    cycles   = in.cycles;
    set_pc(a, (uint32_t)a->pc + in.words);

    res = execute(a, &in, &cycles);
    if (res != AVR_OK) {
        return res;
    }

    if (!i_before && avr_sreg_get_i(a)) {
        a->irq_inhibit = true;
    }

    a->cycles += cycles;
    avr_peripherals_tick(a, cycles);

    if (cycles_out != NULL) {
        *cycles_out = cycles;
    }
    return AVR_OK;
}

avr_result_t avr_run_cycles(avr_t *a, uint64_t cycles)
{
    uint64_t target;

    if (a == NULL) {
        return AVR_ERR_NULL_ARG;
    }

    target = a->cycles + cycles;
    while (a->cycles < target) {
        const avr_result_t res = avr_step(a, NULL);
        if (res != AVR_OK) {
            return res;
        }
    }
    return AVR_OK;
}

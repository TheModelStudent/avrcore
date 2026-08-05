#include <string.h>

#include "avrcore/decode.h"

/* Cycle counts are the ATmega328P (AVRe+, 16-bit PC) column of 7810D 32. */

static void emit(avr_insn_t *o, avr_opcode_t op, uint8_t words, uint8_t cycles)
{
    o->opcode = op;
    o->words  = words;
    o->cycles = cycles;
}

static uint8_t field_d5(uint16_t w) { return (uint8_t)((w >> 4) & 0x1Fu); }
static uint8_t field_r5(uint16_t w) { return (uint8_t)(((w >> 5) & 0x10u) | (w & 0x0Fu)); }
static uint8_t field_d4h(uint16_t w) { return (uint8_t)(16u + ((w >> 4) & 0x0Fu)); }
static uint8_t field_k8(uint16_t w) { return (uint8_t)(((w >> 4) & 0xF0u) | (w & 0x0Fu)); }

/* 7-bit signed branch displacement in bits 9..3. */
static int32_t field_k7(uint16_t w)
{
    uint16_t k = (uint16_t)((w >> 3) & 0x7Fu);
    return (k & 0x40u) ? (int32_t)k - 128 : (int32_t)k;
}

/* 12-bit signed displacement for RJMP and RCALL. */
static int32_t field_k12(uint16_t w)
{
    uint16_t k = (uint16_t)(w & 0x0FFFu);
    return (k & 0x0800u) ? (int32_t)k - 4096 : (int32_t)k;
}

/* LDD/STD displacement, scattered across bits 13, 11, 10 and 2..0. */
static uint8_t field_q(uint16_t w)
{
    return (uint8_t)(((w >> 8) & 0x20u) | ((w >> 7) & 0x18u) | (w & 0x07u));
}

static avr_result_t decode_9(uint16_t w1, uint16_t w2, avr_insn_t *o);
static avr_result_t decode_94(uint16_t w1, uint16_t w2, avr_insn_t *o);

avr_result_t avr_decode(uint16_t w1, uint16_t w2, avr_insn_t *o)
{
    if (o == NULL) {
        return AVR_ERR_NULL_ARG;
    }

    memset(o, 0, sizeof(*o));
    o->words  = 1u;
    o->cycles = 1u;

    switch (w1 >> 12) {
    case 0x0:
        if (w1 == 0x0000u) {
            emit(o, AVR_OP_NOP, 1u, 1u);
            return AVR_OK;
        }
        switch ((w1 >> 8) & 0x0Fu) {
        case 0x1: /* MOVW: both fields name register PAIRS */
            o->d = (uint8_t)(((w1 >> 4) & 0x0Fu) * 2u);
            o->r = (uint8_t)((w1 & 0x0Fu) * 2u);
            emit(o, AVR_OP_MOVW, 1u, 1u);
            return AVR_OK;
        case 0x2:
            o->d = field_d4h(w1);
            o->r = (uint8_t)(16u + (w1 & 0x0Fu));
            emit(o, AVR_OP_MULS, 1u, 2u);
            return AVR_OK;
        case 0x3:
            o->d = (uint8_t)(16u + ((w1 >> 4) & 0x07u));
            o->r = (uint8_t)(16u + (w1 & 0x07u));
            switch (w1 & 0x0088u) {
            case 0x0000u: emit(o, AVR_OP_MULSU,  1u, 2u); return AVR_OK;
            case 0x0008u: emit(o, AVR_OP_FMUL,   1u, 2u); return AVR_OK;
            case 0x0080u: emit(o, AVR_OP_FMULS,  1u, 2u); return AVR_OK;
            default:      emit(o, AVR_OP_FMULSU, 1u, 2u); return AVR_OK;
            }
        default:
            break;
        }
        o->d = field_d5(w1);
        o->r = field_r5(w1);
        switch ((w1 >> 10) & 0x03u) {
        case 0x1: emit(o, AVR_OP_CPC, 1u, 1u); return AVR_OK;
        case 0x2: emit(o, AVR_OP_SBC, 1u, 1u); return AVR_OK;
        case 0x3: emit(o, AVR_OP_ADD, 1u, 1u); return AVR_OK;
        default:  break;
        }
        break;

    case 0x1:
        o->d = field_d5(w1);
        o->r = field_r5(w1);
        switch ((w1 >> 10) & 0x03u) {
        case 0x0: emit(o, AVR_OP_CPSE, 1u, 1u); return AVR_OK;
        case 0x1: emit(o, AVR_OP_CP,   1u, 1u); return AVR_OK;
        case 0x2: emit(o, AVR_OP_SUB,  1u, 1u); return AVR_OK;
        default:  emit(o, AVR_OP_ADC,  1u, 1u); return AVR_OK;
        }

    case 0x2:
        o->d = field_d5(w1);
        o->r = field_r5(w1);
        switch ((w1 >> 10) & 0x03u) {
        case 0x0: emit(o, AVR_OP_AND, 1u, 1u); return AVR_OK;
        case 0x1: emit(o, AVR_OP_EOR, 1u, 1u); return AVR_OK;
        case 0x2: emit(o, AVR_OP_OR,  1u, 1u); return AVR_OK;
        default:  emit(o, AVR_OP_MOV, 1u, 1u); return AVR_OK;
        }

    case 0x3:
        o->d = field_d4h(w1);
        o->K = field_k8(w1);
        emit(o, AVR_OP_CPI, 1u, 1u);
        return AVR_OK;

    case 0x4:
        o->d = field_d4h(w1);
        o->K = field_k8(w1);
        emit(o, AVR_OP_SBCI, 1u, 1u);
        return AVR_OK;

    case 0x5:
        o->d = field_d4h(w1);
        o->K = field_k8(w1);
        emit(o, AVR_OP_SUBI, 1u, 1u);
        return AVR_OK;

    case 0x6:
        o->d = field_d4h(w1);
        o->K = field_k8(w1);
        emit(o, AVR_OP_ORI, 1u, 1u);
        return AVR_OK;

    case 0x7:
        o->d = field_d4h(w1);
        o->K = field_k8(w1);
        emit(o, AVR_OP_ANDI, 1u, 1u);
        return AVR_OK;

    case 0x8:
    case 0xA:
        /* 10q0 qq_d dddd _qqq -- LDD/STD, and LD/ST Y/Z when q == 0. */
        if ((w1 & 0x0200u) != 0u) {
            o->r = field_d5(w1);
        } else {
            o->d = field_d5(w1);
        }
        o->q = field_q(w1);
        {
            const bool store = (w1 & 0x0200u) != 0u;
            const bool use_y = (w1 & 0x0008u) != 0u;
            if (store) {
                emit(o, use_y ? AVR_OP_STD_Y : AVR_OP_STD_Z, 1u, 2u);
            } else {
                emit(o, use_y ? AVR_OP_LDD_Y : AVR_OP_LDD_Z, 1u, 2u);
            }
        }
        return AVR_OK;

    case 0x9:
        return decode_9(w1, w2, o);

    case 0xB:
        o->A = (uint8_t)(((w1 >> 5) & 0x30u) | (w1 & 0x0Fu));
        if ((w1 & 0x0800u) != 0u) {
            o->r = field_d5(w1);
            emit(o, AVR_OP_OUT, 1u, 1u);
        } else {
            o->d = field_d5(w1);
            emit(o, AVR_OP_IN, 1u, 1u);
        }
        return AVR_OK;

    case 0xC:
        o->k = field_k12(w1);
        emit(o, AVR_OP_RJMP, 1u, 2u);
        return AVR_OK;

    case 0xD:
        o->k = field_k12(w1);
        emit(o, AVR_OP_RCALL, 1u, 3u);
        return AVR_OK;

    case 0xE:
        o->d = field_d4h(w1);
        o->K = field_k8(w1);
        emit(o, AVR_OP_LDI, 1u, 1u);
        return AVR_OK;

    case 0xF:
        if ((w1 & 0x0800u) == 0u) {
            o->s = (uint8_t)(w1 & 0x07u);
            o->k = field_k7(w1);
            emit(o, (w1 & 0x0400u) ? AVR_OP_BRBC : AVR_OP_BRBS, 1u, 1u);
            return AVR_OK;
        }
        if ((w1 & 0x0008u) != 0u) {
            break; /* bit 3 must be clear for BLD/BST/SBRC/SBRS */
        }
        o->b = (uint8_t)(w1 & 0x07u);
        switch ((w1 >> 9) & 0x03u) {
        case 0x0: o->d = field_d5(w1); emit(o, AVR_OP_BLD,  1u, 1u); return AVR_OK;
        case 0x1: o->d = field_d5(w1); emit(o, AVR_OP_BST,  1u, 1u); return AVR_OK;
        case 0x2: o->r = field_d5(w1); emit(o, AVR_OP_SBRC, 1u, 1u); return AVR_OK;
        default:  o->r = field_d5(w1); emit(o, AVR_OP_SBRS, 1u, 1u); return AVR_OK;
        }

    default:
        break;
    }

    memset(o, 0, sizeof(*o));
    o->words = 1u;
    return AVR_ERR_ILLEGAL_OPCODE;
}

static avr_result_t decode_9(uint16_t w1, uint16_t w2, avr_insn_t *o)
{
    const uint8_t group = (uint8_t)((w1 >> 9) & 0x07u); /* bits 11..9 */

    switch (group) {
    case 0x0: /* 1001 000d dddd xxxx -- loads */
        o->d = field_d5(w1);
        switch (w1 & 0x0Fu) {
        case 0x0: o->k = (int32_t)w2; emit(o, AVR_OP_LDS, 2u, 2u); return AVR_OK;
        case 0x1: emit(o, AVR_OP_LD_Z_INC, 1u, 2u); return AVR_OK;
        case 0x2: emit(o, AVR_OP_LD_Z_DEC, 1u, 2u); return AVR_OK;
        case 0x4: emit(o, AVR_OP_LPM_Z,     1u, 3u); return AVR_OK;
        case 0x5: emit(o, AVR_OP_LPM_Z_INC, 1u, 3u); return AVR_OK;
        case 0x9: emit(o, AVR_OP_LD_Y_INC, 1u, 2u); return AVR_OK;
        case 0xA: emit(o, AVR_OP_LD_Y_DEC, 1u, 2u); return AVR_OK;
        case 0xC: emit(o, AVR_OP_LD_X,     1u, 2u); return AVR_OK;
        case 0xD: emit(o, AVR_OP_LD_X_INC, 1u, 2u); return AVR_OK;
        case 0xE: emit(o, AVR_OP_LD_X_DEC, 1u, 2u); return AVR_OK;
        case 0xF: emit(o, AVR_OP_POP,      1u, 2u); return AVR_OK;
        default:  break; /* 0x3, 0x6 ELPM, 0x7 ELPM Z+, 0x8, 0xB */
        }
        break;

    case 0x1: /* 1001 001r rrrr xxxx -- stores */
        o->r = field_d5(w1);
        switch (w1 & 0x0Fu) {
        case 0x0: o->k = (int32_t)w2; emit(o, AVR_OP_STS, 2u, 2u); return AVR_OK;
        case 0x1: emit(o, AVR_OP_ST_Z_INC, 1u, 2u); return AVR_OK;
        case 0x2: emit(o, AVR_OP_ST_Z_DEC, 1u, 2u); return AVR_OK;
        case 0x9: emit(o, AVR_OP_ST_Y_INC, 1u, 2u); return AVR_OK;
        case 0xA: emit(o, AVR_OP_ST_Y_DEC, 1u, 2u); return AVR_OK;
        case 0xC: emit(o, AVR_OP_ST_X,     1u, 2u); return AVR_OK;
        case 0xD: emit(o, AVR_OP_ST_X_INC, 1u, 2u); return AVR_OK;
        case 0xE: emit(o, AVR_OP_ST_X_DEC, 1u, 2u); return AVR_OK;
        case 0xF: emit(o, AVR_OP_PUSH,     1u, 2u); return AVR_OK;
        default:  break; /* 0x4-0x7 XCH/LAS/LAC/LAT are XMEGA */
        }
        break;

    case 0x2: /* 1001 010x */
        return decode_94(w1, w2, o);

    case 0x3: /* 1001 011x -- ADIW / SBIW, d names a pair from R24 */
        o->d = (uint8_t)(24u + ((w1 >> 3) & 0x06u));
        o->K = (uint8_t)(((w1 >> 2) & 0x30u) | (w1 & 0x0Fu));
        emit(o, (w1 & 0x0100u) ? AVR_OP_SBIW : AVR_OP_ADIW, 1u, 2u);
        return AVR_OK;

    case 0x4: /* 1001 100x, 1001 101x -- CBI / SBIC / SBI / SBIS */
    case 0x5:
        o->A = (uint8_t)((w1 >> 3) & 0x1Fu);
        o->b = (uint8_t)(w1 & 0x07u);
        switch ((w1 >> 8) & 0x03u) {
        case 0x0: emit(o, AVR_OP_CBI,  1u, 2u); return AVR_OK;
        case 0x1: emit(o, AVR_OP_SBIC, 1u, 1u); return AVR_OK;
        case 0x2: emit(o, AVR_OP_SBI,  1u, 2u); return AVR_OK;
        default:  emit(o, AVR_OP_SBIS, 1u, 1u); return AVR_OK;
        }

    default: /* 0x6, 0x7 -- 1001 11rd dddd rrrr MUL */
        o->d = field_d5(w1);
        o->r = field_r5(w1);
        emit(o, AVR_OP_MUL, 1u, 2u);
        return AVR_OK;
    }

    memset(o, 0, sizeof(*o));
    o->words = 1u;
    return AVR_ERR_ILLEGAL_OPCODE;
}

/* 1001 010x xxxx xxxx -- unary ALU ops, control flow, and the two 32-bit
 * jumps, all sharing one prefix. */
static avr_result_t decode_94(uint16_t w1, uint16_t w2, avr_insn_t *o)
{
    const uint8_t low = (uint8_t)(w1 & 0x0Fu);

    if (low == 0x8u) {
        if ((w1 & 0x0100u) == 0u) { /* 1001 0100 xxxx 1000 -- BSET / BCLR */
            o->s = (uint8_t)((w1 >> 4) & 0x07u);
            emit(o, (w1 & 0x0080u) ? AVR_OP_BCLR : AVR_OP_BSET, 1u, 1u);
            return AVR_OK;
        }
        switch (w1) { /* 1001 0101 xxxx 1000 */
        case 0x9508u: emit(o, AVR_OP_RET,   1u, 4u); return AVR_OK;
        case 0x9518u: emit(o, AVR_OP_RETI,  1u, 4u); return AVR_OK;
        case 0x9588u: emit(o, AVR_OP_SLEEP, 1u, 1u); return AVR_OK;
        case 0x9598u: emit(o, AVR_OP_BREAK, 1u, 1u); return AVR_OK;
        case 0x95A8u: emit(o, AVR_OP_WDR,   1u, 1u); return AVR_OK;
        case 0x95C8u: emit(o, AVR_OP_LPM,   1u, 3u); return AVR_OK;
        case 0x95E8u: emit(o, AVR_OP_SPM,   1u, 4u); return AVR_OK;
        default:      break; /* 0x95D8 ELPM, 0x95F8 SPM Z+ are not on this part */
        }
        memset(o, 0, sizeof(*o));
        o->words = 1u;
        return AVR_ERR_ILLEGAL_OPCODE;
    }

    if (low == 0x9u) {
        if (w1 == 0x9409u) { emit(o, AVR_OP_IJMP,  1u, 2u); return AVR_OK; }
        if (w1 == 0x9509u) { emit(o, AVR_OP_ICALL, 1u, 3u); return AVR_OK; }
        memset(o, 0, sizeof(*o));
        o->words = 1u;
        return AVR_ERR_ILLEGAL_OPCODE; /* EIJMP, EICALL need EIND */
    }

    /* 22-bit word address: bits 21..17 from w1[8:4], bit 16 from w1[0],
     * bits 15..0 from w2. Encodable range exceeds 328P flash; the executor
     * faults on that rather than the decoder. */
    if (low >= 0xCu) {
        o->k = (int32_t)((((uint32_t)(w1 >> 4) & 0x1Fu) << 17) |
                         (((uint32_t)w1 & 0x01u) << 16) | (uint32_t)w2);
        if (low <= 0xDu) {
            emit(o, AVR_OP_JMP, 2u, 3u);
        } else {
            emit(o, AVR_OP_CALL, 2u, 4u);
        }
        return AVR_OK;
    }

    o->d = field_d5(w1);
    switch (low) {
    case 0x0: emit(o, AVR_OP_COM,  1u, 1u); return AVR_OK;
    case 0x1: emit(o, AVR_OP_NEG,  1u, 1u); return AVR_OK;
    case 0x2: emit(o, AVR_OP_SWAP, 1u, 1u); return AVR_OK;
    case 0x3: emit(o, AVR_OP_INC,  1u, 1u); return AVR_OK;
    case 0x5: emit(o, AVR_OP_ASR,  1u, 1u); return AVR_OK;
    case 0x6: emit(o, AVR_OP_LSR,  1u, 1u); return AVR_OK;
    case 0x7: emit(o, AVR_OP_ROR,  1u, 1u); return AVR_OK;
    case 0xA: emit(o, AVR_OP_DEC,  1u, 1u); return AVR_OK;
    default:  break; /* 0x4 reserved, 0xB DES is XMEGA */
    }

    memset(o, 0, sizeof(*o));
    o->words = 1u;
    return AVR_ERR_ILLEGAL_OPCODE;
}

static const char *const mnemonics[AVR_OP_COUNT] = {
    "?",
    "add", "adc", "adiw", "sub", "subi", "sbc", "sbci", "sbiw",
    "and", "andi", "or", "ori", "eor", "com", "neg", "inc", "dec",
    "mul", "muls", "mulsu", "fmul", "fmuls", "fmulsu",
    "rjmp", "ijmp", "jmp", "rcall", "icall", "call", "ret", "reti",
    "cpse", "cp", "cpc", "cpi", "sbrc", "sbrs", "sbic", "sbis", "brbs", "brbc",
    "mov", "movw", "ldi", "lds",
    "ld", "ld", "ld", "ld", "ld", "ldd", "ld", "ld", "ldd",
    "sts",
    "st", "st", "st", "st", "st", "std", "st", "st", "std",
    "lpm", "lpm", "lpm", "spm", "in", "out", "push", "pop",
    "sbi", "cbi", "lsr", "ror", "asr", "swap", "bset", "bclr", "bst", "bld",
    "nop", "sleep", "wdr", "break"
};

const char *avr_opcode_mnemonic(avr_opcode_t opcode)
{
    if ((unsigned int)opcode >= (unsigned int)AVR_OP_COUNT) {
        return "?";
    }
    return mnemonics[opcode];
}

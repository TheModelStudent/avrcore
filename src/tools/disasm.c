#include "disasm.h"

#include <stdio.h>

/* Alias mnemonics the decoder cannot recover, indexed by SREG bit. */
static const char *const brbs_names[8] = {
    "brcs", "breq", "brmi", "brvs", "brlt", "brhs", "brts", "brie"
};
static const char *const brbc_names[8] = {
    "brcc", "brne", "brpl", "brvc", "brge", "brhc", "brtc", "brid"
};
static const char *const bset_names[8] = {
    "sec", "sez", "sen", "sev", "ses", "seh", "set", "sei"
};
static const char *const bclr_names[8] = {
    "clc", "clz", "cln", "clv", "cls", "clh", "clt", "cli"
};

char *avr_disasm(char *buf, size_t size, const avr_insn_t *in, uint16_t pc)
{
    const char *m = avr_opcode_mnemonic(in->opcode);
    /* Branch targets are printed as byte addresses to match the address
     * column and avr-objdump, but k and pc are both word counts. */
    const uint16_t next = (uint16_t)(pc + in->words);

    switch (in->opcode) {
    case AVR_OP_ADD:
        if (in->d == in->r) { (void)snprintf(buf, size, "lsl r%u", in->d); break; }
        (void)snprintf(buf, size, "add r%u, r%u", in->d, in->r);
        break;
    case AVR_OP_ADC:
        if (in->d == in->r) { (void)snprintf(buf, size, "rol r%u", in->d); break; }
        (void)snprintf(buf, size, "adc r%u, r%u", in->d, in->r);
        break;
    case AVR_OP_AND:
        if (in->d == in->r) { (void)snprintf(buf, size, "tst r%u", in->d); break; }
        (void)snprintf(buf, size, "and r%u, r%u", in->d, in->r);
        break;
    case AVR_OP_EOR:
        if (in->d == in->r) { (void)snprintf(buf, size, "clr r%u", in->d); break; }
        (void)snprintf(buf, size, "eor r%u, r%u", in->d, in->r);
        break;
    case AVR_OP_LDI:
        if (in->K == 0xFFu) { (void)snprintf(buf, size, "ser r%u", in->d); break; }
        (void)snprintf(buf, size, "ldi r%u, 0x%02X", in->d, in->K);
        break;

    case AVR_OP_SUB: case AVR_OP_SBC: case AVR_OP_OR:
    case AVR_OP_MOV: case AVR_OP_CP:  case AVR_OP_CPC:
    case AVR_OP_CPSE: case AVR_OP_MUL:
        (void)snprintf(buf, size, "%s r%u, r%u", m, in->d, in->r);
        break;
    case AVR_OP_MULS: case AVR_OP_MULSU:
    case AVR_OP_FMUL: case AVR_OP_FMULS: case AVR_OP_FMULSU:
        (void)snprintf(buf, size, "%s r%u, r%u", m, in->d, in->r);
        break;
    case AVR_OP_MOVW:
        (void)snprintf(buf, size, "movw r%u:r%u, r%u:r%u",
                       in->d + 1u, in->d, in->r + 1u, in->r);
        break;

    case AVR_OP_SUBI: case AVR_OP_SBCI: case AVR_OP_ANDI:
    case AVR_OP_ORI:  case AVR_OP_CPI:
        (void)snprintf(buf, size, "%s r%u, 0x%02X", m, in->d, in->K);
        break;
    case AVR_OP_ADIW: case AVR_OP_SBIW:
        (void)snprintf(buf, size, "%s r%u:r%u, %u", m, in->d + 1u, in->d, in->K);
        break;

    case AVR_OP_COM: case AVR_OP_NEG: case AVR_OP_INC: case AVR_OP_DEC:
    case AVR_OP_LSR: case AVR_OP_ROR: case AVR_OP_ASR: case AVR_OP_SWAP:
    case AVR_OP_POP:
        (void)snprintf(buf, size, "%s r%u", m, in->d);
        break;
    case AVR_OP_PUSH:
        (void)snprintf(buf, size, "push r%u", in->r);
        break;

    case AVR_OP_LDS:
        (void)snprintf(buf, size, "lds r%u, 0x%04lX", in->d, (unsigned long)in->k);
        break;
    case AVR_OP_STS:
        (void)snprintf(buf, size, "sts 0x%04lX, r%u", (unsigned long)in->k, in->r);
        break;

    case AVR_OP_LD_X:     (void)snprintf(buf, size, "ld r%u, X",  in->d); break;
    case AVR_OP_LD_X_INC: (void)snprintf(buf, size, "ld r%u, X+", in->d); break;
    case AVR_OP_LD_X_DEC: (void)snprintf(buf, size, "ld r%u, -X", in->d); break;
    case AVR_OP_LD_Y_INC: (void)snprintf(buf, size, "ld r%u, Y+", in->d); break;
    case AVR_OP_LD_Y_DEC: (void)snprintf(buf, size, "ld r%u, -Y", in->d); break;
    case AVR_OP_LD_Z_INC: (void)snprintf(buf, size, "ld r%u, Z+", in->d); break;
    case AVR_OP_LD_Z_DEC: (void)snprintf(buf, size, "ld r%u, -Z", in->d); break;
    case AVR_OP_LDD_Y:
        if (in->q == 0u) { (void)snprintf(buf, size, "ld r%u, Y", in->d); break; }
        (void)snprintf(buf, size, "ldd r%u, Y+%u", in->d, in->q);
        break;
    case AVR_OP_LDD_Z:
        if (in->q == 0u) { (void)snprintf(buf, size, "ld r%u, Z", in->d); break; }
        (void)snprintf(buf, size, "ldd r%u, Z+%u", in->d, in->q);
        break;

    case AVR_OP_ST_X:     (void)snprintf(buf, size, "st X, r%u",  in->r); break;
    case AVR_OP_ST_X_INC: (void)snprintf(buf, size, "st X+, r%u", in->r); break;
    case AVR_OP_ST_X_DEC: (void)snprintf(buf, size, "st -X, r%u", in->r); break;
    case AVR_OP_ST_Y_INC: (void)snprintf(buf, size, "st Y+, r%u", in->r); break;
    case AVR_OP_ST_Y_DEC: (void)snprintf(buf, size, "st -Y, r%u", in->r); break;
    case AVR_OP_ST_Z_INC: (void)snprintf(buf, size, "st Z+, r%u", in->r); break;
    case AVR_OP_ST_Z_DEC: (void)snprintf(buf, size, "st -Z, r%u", in->r); break;
    case AVR_OP_STD_Y:
        if (in->q == 0u) { (void)snprintf(buf, size, "st Y, r%u", in->r); break; }
        (void)snprintf(buf, size, "std Y+%u, r%u", in->q, in->r);
        break;
    case AVR_OP_STD_Z:
        if (in->q == 0u) { (void)snprintf(buf, size, "st Z, r%u", in->r); break; }
        (void)snprintf(buf, size, "std Z+%u, r%u", in->q, in->r);
        break;

    case AVR_OP_LPM:       (void)snprintf(buf, size, "lpm"); break;
    case AVR_OP_LPM_Z:     (void)snprintf(buf, size, "lpm r%u, Z",  in->d); break;
    case AVR_OP_LPM_Z_INC: (void)snprintf(buf, size, "lpm r%u, Z+", in->d); break;

    case AVR_OP_IN:  (void)snprintf(buf, size, "in r%u, 0x%02X",  in->d, in->A); break;
    case AVR_OP_OUT: (void)snprintf(buf, size, "out 0x%02X, r%u", in->A, in->r); break;

    case AVR_OP_SBI: case AVR_OP_CBI: case AVR_OP_SBIC: case AVR_OP_SBIS:
        (void)snprintf(buf, size, "%s 0x%02X, %u", m, in->A, in->b);
        break;
    case AVR_OP_BST: case AVR_OP_BLD:
        (void)snprintf(buf, size, "%s r%u, %u", m, in->d, in->b);
        break;
    case AVR_OP_SBRC: case AVR_OP_SBRS:
        (void)snprintf(buf, size, "%s r%u, %u", m, in->r, in->b);
        break;

    case AVR_OP_BSET: (void)snprintf(buf, size, "%s", bset_names[in->s & 7u]); break;
    case AVR_OP_BCLR: (void)snprintf(buf, size, "%s", bclr_names[in->s & 7u]); break;
    case AVR_OP_BRBS:
        (void)snprintf(buf, size, "%s .%+ld\t; 0x%04X", brbs_names[in->s & 7u],
                       (long)in->k * 2, (unsigned)(uint16_t)((next + (uint16_t)in->k) * 2u));
        break;
    case AVR_OP_BRBC:
        (void)snprintf(buf, size, "%s .%+ld\t; 0x%04X", brbc_names[in->s & 7u],
                       (long)in->k * 2, (unsigned)(uint16_t)((next + (uint16_t)in->k) * 2u));
        break;

    case AVR_OP_RJMP:
        (void)snprintf(buf, size, "rjmp .%+ld\t; 0x%04X", (long)in->k * 2,
                       (unsigned)(uint16_t)((next + (uint16_t)in->k) * 2u));
        break;
    case AVR_OP_RCALL:
        (void)snprintf(buf, size, "rcall .%+ld\t; 0x%04X", (long)in->k * 2,
                       (unsigned)(uint16_t)((next + (uint16_t)in->k) * 2u));
        break;
    case AVR_OP_JMP:
        (void)snprintf(buf, size, "jmp 0x%04lX", (unsigned long)in->k * 2u);
        break;
    case AVR_OP_CALL:
        (void)snprintf(buf, size, "call 0x%04lX", (unsigned long)in->k * 2u);
        break;

    case AVR_OP_INVALID:
        (void)snprintf(buf, size, ".word");
        break;
    default:
        (void)snprintf(buf, size, "%s", m);
        break;
    }

    return buf;
}

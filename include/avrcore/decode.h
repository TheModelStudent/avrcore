/*
 * Instruction decoder.
 *
 * Pure function of one or two words, no machine state involved. That makes it
 * easy to test by brute force (test_decode.c walks all 65536 first words) and
 * lets the disassembler use it without spinning up an avr_t.
 *
 * A handful of mnemonics share an encoding with another instruction, so no
 * decoder can tell them apart. The decoder emits the base opcode and the
 * disassembler picks which name to print:
 *
 *   lsl Rd -> add Rd,Rd    rol Rd -> adc Rd,Rd    tst Rd -> and Rd,Rd
 *   clr Rd -> eor Rd,Rd    ser Rd -> ldi Rd,0xFF
 *   sbr/cbr -> ori/andi    sei, cli etc -> bset/bclr
 *   breq, brne etc -> brbs/brbc          ld Rd,Y -> ldd Rd,Y+0
 *
 * Encodings belonging to other AVR parts come back as AVR_OP_INVALID: ELPM
 * (wants RAMPZ), EIJMP and EICALL (want EIND), SPM Z+, and the XMEGA-only
 * DES, XCH, LAS, LAC, LAT. JMP and CALL past the end of flash decode fine and
 * are left for the executor to complain about.
 *
 * Field names match the instruction set manual, so Rd is `d` and Rr is `r`.
 * Single-register memory ops only fill in the one the manual names, so LD and
 * POP set `d` while ST and PUSH set `r`.
 */
#ifndef AVRCORE_DECODE_H
#define AVRCORE_DECODE_H

#include <stdint.h>

#include "avrcore/avr.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AVR_OP_INVALID = 0,

    AVR_OP_ADD, AVR_OP_ADC, AVR_OP_ADIW,
    AVR_OP_SUB, AVR_OP_SUBI, AVR_OP_SBC, AVR_OP_SBCI, AVR_OP_SBIW,
    AVR_OP_AND, AVR_OP_ANDI, AVR_OP_OR, AVR_OP_ORI, AVR_OP_EOR,
    AVR_OP_COM, AVR_OP_NEG, AVR_OP_INC, AVR_OP_DEC,
    AVR_OP_MUL, AVR_OP_MULS, AVR_OP_MULSU,
    AVR_OP_FMUL, AVR_OP_FMULS, AVR_OP_FMULSU,

    AVR_OP_RJMP, AVR_OP_IJMP, AVR_OP_JMP,
    AVR_OP_RCALL, AVR_OP_ICALL, AVR_OP_CALL,
    AVR_OP_RET, AVR_OP_RETI,
    AVR_OP_CPSE, AVR_OP_CP, AVR_OP_CPC, AVR_OP_CPI,
    AVR_OP_SBRC, AVR_OP_SBRS, AVR_OP_SBIC, AVR_OP_SBIS,
    AVR_OP_BRBS, AVR_OP_BRBC,

    AVR_OP_MOV, AVR_OP_MOVW, AVR_OP_LDI, AVR_OP_LDS,
    AVR_OP_LD_X, AVR_OP_LD_X_INC, AVR_OP_LD_X_DEC,
    AVR_OP_LD_Y_INC, AVR_OP_LD_Y_DEC, AVR_OP_LDD_Y,
    AVR_OP_LD_Z_INC, AVR_OP_LD_Z_DEC, AVR_OP_LDD_Z,
    AVR_OP_STS,
    AVR_OP_ST_X, AVR_OP_ST_X_INC, AVR_OP_ST_X_DEC,
    AVR_OP_ST_Y_INC, AVR_OP_ST_Y_DEC, AVR_OP_STD_Y,
    AVR_OP_ST_Z_INC, AVR_OP_ST_Z_DEC, AVR_OP_STD_Z,
    AVR_OP_LPM, AVR_OP_LPM_Z, AVR_OP_LPM_Z_INC, AVR_OP_SPM,
    AVR_OP_IN, AVR_OP_OUT, AVR_OP_PUSH, AVR_OP_POP,

    AVR_OP_SBI, AVR_OP_CBI,
    AVR_OP_LSR, AVR_OP_ROR, AVR_OP_ASR, AVR_OP_SWAP,
    AVR_OP_BSET, AVR_OP_BCLR, AVR_OP_BST, AVR_OP_BLD,

    AVR_OP_NOP, AVR_OP_SLEEP, AVR_OP_WDR, AVR_OP_BREAK,

    AVR_OP_COUNT
} avr_opcode_t;

/*
 * Unused fields come back zero. `cycles` is the base cost only, meaning a
 * branch that isn't taken and a skip that doesn't skip; the executor adds the
 * penalty, since you can't know at decode time.
 */
typedef struct {
    avr_opcode_t opcode;
    uint8_t      d;
    uint8_t      r;
    uint8_t      K;
    uint8_t      b;
    uint8_t      q;
    uint8_t      s;
    uint8_t      A;
    int32_t      k;
    uint8_t      words;
    uint8_t      cycles;
} avr_insn_t;

/*
 * word2 is the word after this one, and only the four 32-bit instructions
 * (LDS, STS, JMP, CALL) care. Pass 0 if you don't have it, then check
 * out->words before trusting out->k.
 *
 * *out is always written, even on failure, where you get a zeroed struct with
 * AVR_OP_INVALID and words == 1.
 */
avr_result_t avr_decode(uint16_t word1, uint16_t word2, avr_insn_t *out);

/* Lowercase mnemonic, pointing into rodata. Never NULL; "?" if the opcode is
 * out of range. Alias names are the disassembler's problem. */
const char *avr_opcode_mnemonic(avr_opcode_t opcode);

#ifdef __cplusplus
}
#endif

#endif

/*
 * SREG updates, one function per class of instruction.
 *
 * These are separate functions instead of code inlined into the interpreter
 * because flag handling is the part of an emulator most likely to be quietly
 * wrong, and pulling it out means it can be tested on its own. V and S are
 * where it usually goes bad: the obvious shortcut, "V is the carry out of bit
 * 6 XOR the carry out of bit 7", is right for ADD and wrong for NEG, INC,
 * DEC, the shifts, and the word instructions, each of which the datasheet
 * defines its own way.
 *
 * Each one below is a transcription of the Boolean expression printed in the
 * instruction set manual, in the manual's own notation, so you can check them
 * against the document line by line. test_flags.c then checks them against a
 * separate implementation that uses wider integers instead of bit formulas.
 *
 * Manual notation: Rd is the destination before the operation, Rr the source,
 * R the result, and Rd7 means bit 7 of Rd.
 */
#ifndef AVRCORE_FLAGS_H
#define AVRCORE_FLAGS_H

#include "avrcore/avr.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * ADD and ADC. The manual gives one set of rules for both, since the carry-in
 * changes R but not the shape of the expressions.
 *
 *   H = Rd3.Rr3 + Rr3./R3 + /R3.Rd3
 *   V = Rd7.Rr7./R7 + /Rd7./Rr7.R7
 *   C = Rd7.Rr7 + Rr7./R7 + /R7.Rd7
 */
void avr_flags_add8(avr_t *avr, uint8_t rd, uint8_t rr, uint8_t result);

/*
 * SUB, SUBI, CP. C is a borrow here, not a carry.
 *
 *   H = /Rd3.Rr3 + Rr3.R3 + R3./Rd3
 *   V = Rd7./Rr7./R7 + /Rd7.Rr7.R7
 *   C = /Rd7.Rr7 + Rr7.R7 + R7./Rd7
 */
void avr_flags_sub8(avr_t *avr, uint8_t rd, uint8_t rr, uint8_t result);

/*
 * SBC, SBCI, CPC. Same as sub8 except Z is sticky: the old Z gets ANDed in,
 * so a multi-byte compare accumulates one answer across several instructions.
 * Miss this and every 16- and 32-bit comparison avr-gcc emits breaks, quietly,
 * because the low byte usually is zero.
 */
void avr_flags_sbc8(avr_t *avr, uint8_t rd, uint8_t rr, uint8_t result);

/* AND, ANDI, OR, ORI, EOR. V clears, H and C are left alone. */
void avr_flags_logic8(avr_t *avr, uint8_t result);

/* COM. Sets C unconditionally, so you can follow it with a rotate. */
void avr_flags_com(avr_t *avr, uint8_t result);

/* NEG. H = R3 + /Rd3, V = (R == 0x80), C = (R != 0). Nothing shared with
 * ADD or SUB. */
void avr_flags_neg(avr_t *avr, uint8_t rd, uint8_t result);

/* INC and DEC leave C and H alone on purpose, so you can run a loop counter
 * without disturbing a carry moving through a multi-byte add. */
void avr_flags_inc(avr_t *avr, uint8_t result);
void avr_flags_dec(avr_t *avr, uint8_t result);

/*
 * ADIW and SBIW work off bit 15 of the result and bit 7 of the operand's high
 * byte, which is why two calls to the 8-bit versions won't do.
 *
 *   ADIW: V = /Rdh7.R15   C = /R15.Rdh7
 *   SBIW: V = Rdh7./R15   C = R15./Rdh7
 */
void avr_flags_adiw(avr_t *avr, uint16_t before, uint16_t result);
void avr_flags_sbiw(avr_t *avr, uint16_t before, uint16_t result);

/*
 * LSR, ROR, ASR, and LSL/ROL by way of the ADD/ADC aliases. V is N^C using
 * the NEW carry, i.e. the bit that just fell out, which is the manual's way
 * of saying "the sign flipped" -- so C has to be worked out before V.
 */
void avr_flags_shift_right(avr_t *avr, uint8_t result, bool carry_out);

/* The multiplies. Only C and Z move. C is bit 15 for the integer forms and
 * bit 16 for the fractional ones, so the caller passes it in rather than
 * having this guess which multiply happened. */
void avr_flags_mul(avr_t *avr, uint16_t result, bool carry);

#ifdef __cplusplus
}
#endif

#endif

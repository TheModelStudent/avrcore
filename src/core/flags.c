#include "avrcore/flags.h"

/* Bools rather than bit arithmetic: ~ on an unsigned int leaves high bits set
 * and the masking is easy to misplace. */
/* The casts matter: uint8_t promotes to signed int before the shift. */
static bool bit8(uint8_t v, unsigned n) { return (((unsigned int)v >> n) & 1u) != 0u; }
static bool bit16(uint16_t v, unsigned n) { return (((unsigned int)v >> n) & 1u) != 0u; }

static void set_nsz8(avr_t *a, uint8_t r)
{
    const bool n = bit8(r, 7);
    avr_sreg_set_n(a, n);
    avr_sreg_set_s(a, n != avr_sreg_get_v(a));
    avr_sreg_set_z(a, r == 0u);
}

static void set_nsz16(avr_t *a, uint16_t r)
{
    const bool n = bit16(r, 15);
    avr_sreg_set_n(a, n);
    avr_sreg_set_s(a, n != avr_sreg_get_v(a));
    avr_sreg_set_z(a, r == 0u);
}

void avr_flags_add8(avr_t *a, uint8_t rd, uint8_t rr, uint8_t result)
{
    const bool d3 = bit8(rd, 3), r3 = bit8(rr, 3), s3 = bit8(result, 3);
    const bool d7 = bit8(rd, 7), r7 = bit8(rr, 7), s7 = bit8(result, 7);

    avr_sreg_set_h(a, (d3 && r3) || (r3 && !s3) || (!s3 && d3));
    avr_sreg_set_v(a, (d7 && r7 && !s7) || (!d7 && !r7 && s7));
    avr_sreg_set_c(a, (d7 && r7) || (r7 && !s7) || (!s7 && d7));
    set_nsz8(a, result);
}

void avr_flags_sub8(avr_t *a, uint8_t rd, uint8_t rr, uint8_t result)
{
    const bool d3 = bit8(rd, 3), r3 = bit8(rr, 3), s3 = bit8(result, 3);
    const bool d7 = bit8(rd, 7), r7 = bit8(rr, 7), s7 = bit8(result, 7);

    avr_sreg_set_h(a, (!d3 && r3) || (r3 && s3) || (s3 && !d3));
    avr_sreg_set_v(a, (d7 && !r7 && !s7) || (!d7 && r7 && s7));
    avr_sreg_set_c(a, (!d7 && r7) || (r7 && s7) || (s7 && !d7));
    set_nsz8(a, result);
}

void avr_flags_sbc8(avr_t *a, uint8_t rd, uint8_t rr, uint8_t result)
{
    const bool prev_z = avr_sreg_get_z(a);
    avr_flags_sub8(a, rd, rr, result);
    avr_sreg_set_z(a, (result == 0u) && prev_z);
}

void avr_flags_logic8(avr_t *a, uint8_t result)
{
    avr_sreg_set_v(a, false);
    set_nsz8(a, result);
}

void avr_flags_com(avr_t *a, uint8_t result)
{
    avr_sreg_set_v(a, false);
    avr_sreg_set_c(a, true);
    set_nsz8(a, result);
}

void avr_flags_neg(avr_t *a, uint8_t rd, uint8_t result)
{
    avr_sreg_set_h(a, bit8(result, 3) || !bit8(rd, 3));
    avr_sreg_set_v(a, result == 0x80u);
    avr_sreg_set_c(a, result != 0x00u);
    set_nsz8(a, result);
}

void avr_flags_inc(avr_t *a, uint8_t result)
{
    avr_sreg_set_v(a, result == 0x80u);
    set_nsz8(a, result);
}

void avr_flags_dec(avr_t *a, uint8_t result)
{
    avr_sreg_set_v(a, result == 0x7Fu);
    set_nsz8(a, result);
}

void avr_flags_adiw(avr_t *a, uint16_t before, uint16_t result)
{
    const bool h7 = bit16(before, 15), r15 = bit16(result, 15);
    avr_sreg_set_v(a, !h7 && r15);
    avr_sreg_set_c(a, !r15 && h7);
    set_nsz16(a, result);
}

void avr_flags_sbiw(avr_t *a, uint16_t before, uint16_t result)
{
    const bool h7 = bit16(before, 15), r15 = bit16(result, 15);
    avr_sreg_set_v(a, h7 && !r15);
    avr_sreg_set_c(a, r15 && !h7);
    set_nsz16(a, result);
}

void avr_flags_shift_right(avr_t *a, uint8_t result, bool carry_out)
{
    const bool n = bit8(result, 7);
    avr_sreg_set_c(a, carry_out);
    avr_sreg_set_n(a, n);
    avr_sreg_set_v(a, n != carry_out);
    avr_sreg_set_s(a, n != avr_sreg_get_v(a));
    avr_sreg_set_z(a, result == 0u);
}

void avr_flags_mul(avr_t *a, uint16_t result, bool carry)
{
    avr_sreg_set_c(a, carry);
    avr_sreg_set_z(a, result == 0u);
}

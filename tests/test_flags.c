/*
 * flags.c copies the Boolean expressions out of the manual. This file works
 * the same answers out a different way, with wider integers, and compares.
 * Getting two independent derivations to agree across every input is worth a
 * lot more than either one passing a handful of hand-picked cases.
 */
#include "avrcore/flags.h"
#include "harness.h"

static avr_t machine;

static void reset_sreg(uint8_t initial)
{
    machine.sreg = initial;
}

typedef struct {
    bool h, v, c, n, s, z;
} flags_t;

static flags_t actual(void)
{
    flags_t f;
    f.h = avr_sreg_get_h(&machine);
    f.v = avr_sreg_get_v(&machine);
    f.c = avr_sreg_get_c(&machine);
    f.n = avr_sreg_get_n(&machine);
    f.s = avr_sreg_get_s(&machine);
    f.z = avr_sreg_get_z(&machine);
    return f;
}

static int compare(const char *what, unsigned rd, unsigned rr, unsigned cin,
                   flags_t got, flags_t want)
{
    if (got.h == want.h && got.v == want.v && got.c == want.c &&
        got.n == want.n && got.s == want.s && got.z == want.z) {
        return 0;
    }
    (void)printf("  FAIL %s rd=%02X rr=%02X cin=%u: "
                 "got HVCNSZ=%d%d%d%d%d%d want %d%d%d%d%d%d\n",
                 what, rd, rr, cin,
                 got.h, got.v, got.c, got.n, got.s, got.z,
                 want.h, want.v, want.c, want.n, want.s, want.z);
    return 1;
}

static void test_add(void)
{
    int bad = 0;

    for (unsigned cin = 0u; cin <= 1u; cin++) {
        for (unsigned rd = 0u; rd < 256u; rd++) {
            for (unsigned rr = 0u; rr < 256u; rr++) {
                const unsigned wide   = rd + rr + cin;
                const uint8_t  result = (uint8_t)wide;
                const int      signed_sum = (int)(int8_t)rd + (int)(int8_t)rr + (int)cin;
                flags_t        want;

                want.c = wide > 0xFFu;
                want.h = ((rd & 0x0Fu) + (rr & 0x0Fu) + cin) > 0x0Fu;
                want.v = signed_sum > 127 || signed_sum < -128;
                want.n = (result & 0x80u) != 0u;
                want.z = result == 0u;
                want.s = want.n != want.v;

                reset_sreg(0u);
                avr_flags_add8(&machine, (uint8_t)rd, (uint8_t)rr, result);
                bad += compare("add", rd, rr, cin, actual(), want);
                if (bad > 8) { CHECK(bad == 0); return; }
            }
        }
    }
    CHECK_EQ(bad, 0);
}

static void test_sub(void)
{
    int bad = 0;

    for (unsigned bin = 0u; bin <= 1u; bin++) {
        for (unsigned rd = 0u; rd < 256u; rd++) {
            for (unsigned rr = 0u; rr < 256u; rr++) {
                const uint8_t result = (uint8_t)(rd - rr - bin);
                const int     signed_diff = (int)(int8_t)rd - (int)(int8_t)rr - (int)bin;
                flags_t       want;

                want.c = rd < (rr + bin);
                want.h = (rd & 0x0Fu) < ((rr & 0x0Fu) + bin);
                want.v = signed_diff > 127 || signed_diff < -128;
                want.n = (result & 0x80u) != 0u;
                want.z = result == 0u;
                want.s = want.n != want.v;

                reset_sreg(0u);
                avr_flags_sub8(&machine, (uint8_t)rd, (uint8_t)rr, result);
                bad += compare("sub", rd, rr, bin, actual(), want);
                if (bad > 8) { CHECK(bad == 0); return; }
            }
        }
    }
    CHECK_EQ(bad, 0);
}

/* SBC differs from SUB only in Z, which is ANDed with its previous value.
 * That single behaviour is what breaks multi-byte compares when missed. */
static void test_sbc_sticky_z(void)
{
    int bad = 0;

    for (unsigned prev_z = 0u; prev_z <= 1u; prev_z++) {
        for (unsigned rd = 0u; rd < 256u; rd++) {
            for (unsigned rr = 0u; rr < 256u; rr++) {
                const uint8_t result = (uint8_t)(rd - rr);
                const bool    want_z = (result == 0u) && (prev_z != 0u);

                reset_sreg((uint8_t)(prev_z << AVR_SREG_Z));
                avr_flags_sbc8(&machine, (uint8_t)rd, (uint8_t)rr, result);
                if (avr_sreg_get_z(&machine) != want_z) {
                    bad++;
                }
            }
        }
    }
    CHECK_EQ(bad, 0);

    /* The concrete case: comparing 0x0100 with 0x0100 must leave Z set, and
     * comparing 0x0100 with 0x0200 must not. */
    reset_sreg(0u);
    avr_flags_sub8(&machine, 0x00u, 0x00u, 0x00u);
    avr_flags_sbc8(&machine, 0x01u, 0x01u, 0x00u);
    CHECK(avr_sreg_get_z(&machine));

    reset_sreg(0u);
    avr_flags_sub8(&machine, 0x00u, 0x00u, 0x00u);
    avr_flags_sbc8(&machine, 0x01u, 0x02u, 0xFFu);
    CHECK(!avr_sreg_get_z(&machine));
}

static void test_logic_com_neg(void)
{
    for (unsigned v = 0u; v < 256u; v++) {
        const uint8_t r = (uint8_t)v;

        reset_sreg(0xFFu);
        avr_flags_logic8(&machine, r);
        CHECK(!avr_sreg_get_v(&machine));
        CHECK_EQ(avr_sreg_get_n(&machine), (r & 0x80u) != 0u);
        CHECK_EQ(avr_sreg_get_z(&machine), r == 0u);
        CHECK_EQ(avr_sreg_get_s(&machine), ((r & 0x80u) != 0u));
        CHECK(avr_sreg_get_c(&machine)); /* logic ops leave C alone */

        reset_sreg(0u);
        avr_flags_com(&machine, r);
        CHECK(avr_sreg_get_c(&machine)); /* COM always sets C */
        CHECK(!avr_sreg_get_v(&machine));

        reset_sreg(0u);
        avr_flags_neg(&machine, (uint8_t)(0u - r), r);
        CHECK_EQ(avr_sreg_get_c(&machine), r != 0u);
        CHECK_EQ(avr_sreg_get_v(&machine), r == 0x80u);
    }
}

static void test_inc_dec(void)
{
    for (unsigned v = 0u; v < 256u; v++) {
        const uint8_t r = (uint8_t)v;

        reset_sreg(0xFFu);
        avr_flags_inc(&machine, r);
        CHECK_EQ(avr_sreg_get_v(&machine), r == 0x80u);
        CHECK(avr_sreg_get_c(&machine)); /* INC must not touch C */
        CHECK(avr_sreg_get_h(&machine)); /* nor H */

        reset_sreg(0xFFu);
        avr_flags_dec(&machine, r);
        CHECK_EQ(avr_sreg_get_v(&machine), r == 0x7Fu);
        CHECK(avr_sreg_get_c(&machine));
        CHECK(avr_sreg_get_h(&machine));
    }
}

static void test_shift(void)
{
    for (unsigned v = 0u; v < 256u; v++) {
        const uint8_t rd  = (uint8_t)v;
        const uint8_t res = (uint8_t)(rd >> 1);
        const bool    cout = (rd & 1u) != 0u;
        const bool    n    = (res & 0x80u) != 0u;

        reset_sreg(0u);
        avr_flags_shift_right(&machine, res, cout);
        CHECK_EQ(avr_sreg_get_c(&machine), cout);
        CHECK_EQ(avr_sreg_get_n(&machine), n);
        CHECK_EQ(avr_sreg_get_v(&machine), n != cout);
        CHECK_EQ(avr_sreg_get_s(&machine), n != (n != cout));
        CHECK_EQ(avr_sreg_get_z(&machine), res == 0u);
    }
}

static void test_word_ops(void)
{
    static const uint16_t interesting[] = {
        0x0000u, 0x0001u, 0x007Fu, 0x0080u, 0x00FFu, 0x0100u,
        0x7FFEu, 0x7FFFu, 0x8000u, 0x8001u, 0xFFFEu, 0xFFFFu, 0x1234u
    };
    int bad = 0;

    for (size_t i = 0u; i < sizeof(interesting) / sizeof(interesting[0]); i++) {
        for (unsigned k = 0u; k <= 63u; k++) {
            const uint16_t before = interesting[i];
            uint16_t       result;
            int32_t        wide;

            result = (uint16_t)(before + k);
            wide   = (int32_t)(int16_t)before + (int32_t)k;
            reset_sreg(0u);
            avr_flags_adiw(&machine, before, result);
            if (avr_sreg_get_c(&machine) != (((uint32_t)before + k) > 0xFFFFu) ||
                avr_sreg_get_v(&machine) != (wide > 32767) ||
                avr_sreg_get_z(&machine) != (result == 0u) ||
                avr_sreg_get_n(&machine) != ((result & 0x8000u) != 0u)) {
                bad++;
            }

            result = (uint16_t)(before - k);
            wide   = (int32_t)(int16_t)before - (int32_t)k;
            reset_sreg(0u);
            avr_flags_sbiw(&machine, before, result);
            if (avr_sreg_get_c(&machine) != (before < k) ||
                avr_sreg_get_v(&machine) != (wide < -32768) ||
                avr_sreg_get_z(&machine) != (result == 0u) ||
                avr_sreg_get_n(&machine) != ((result & 0x8000u) != 0u)) {
                bad++;
            }
        }
    }
    CHECK_EQ(bad, 0);
}

static void test_mul(void)
{
    reset_sreg(0xFFu);
    avr_flags_mul(&machine, 0u, false);
    CHECK(avr_sreg_get_z(&machine));
    CHECK(!avr_sreg_get_c(&machine));

    reset_sreg(0u);
    avr_flags_mul(&machine, 0x8000u, true);
    CHECK(!avr_sreg_get_z(&machine));
    CHECK(avr_sreg_get_c(&machine));
    CHECK(!avr_sreg_get_n(&machine)); /* MUL touches only C and Z */
}

int main(void)
{
    (void)avr_init(&machine);
    test_add();
    test_sub();
    test_sbc_sticky_z();
    test_logic_com_neg();
    test_inc_dec();
    test_shift();
    test_word_ops();
    test_mul();
    TEST_MAIN_END();
}

/*
 * Two halves: a sweep over all 65536 possible first words checking nothing
 * structurally impossible comes back, then spot checks of specific encodings
 * against the instruction set manual.
 */
#include <string.h>

#include "harness.h"

static void sweep_all_words(void)
{
    unsigned int decoded = 0u, invalid = 0u;

    for (uint32_t w = 0u; w <= 0xFFFFu; w++) {
        avr_insn_t   in;
        const avr_result_t res = avr_decode((uint16_t)w, 0x1234u, &in);

        if (res == AVR_OK) {
            decoded++;
            /* Every accepted word must produce a real opcode, a length the
             * fetcher understands, and a nonzero cost. */
            CHECK(in.opcode != AVR_OP_INVALID);
            CHECK(in.words == 1u || in.words == 2u);
            CHECK(in.cycles >= 1u && in.cycles <= 5u);
            CHECK(in.d < 32u);
            CHECK(in.r < 32u);
            CHECK(in.b < 8u);
            CHECK(in.s < 8u);
            CHECK(in.q < 64u);
            CHECK(in.A < 64u);
        } else {
            invalid++;
            CHECK_EQ(res, AVR_ERR_ILLEGAL_OPCODE);
            CHECK_EQ(in.opcode, AVR_OP_INVALID);
            CHECK_EQ(in.words, 1u);
        }
    }

    (void)printf("  sweep: %u decoded, %u rejected\n", decoded, invalid);
    /* The AVRe+ map is dense; a decoder that accepted only a sliver or
     * everything would still pass the per-word checks above. */
    CHECK(decoded > 60000u);
    CHECK(invalid > 0u);
}

static void check_one(uint16_t w1, uint16_t w2, avr_opcode_t op, uint8_t words, uint8_t cycles)
{
    avr_insn_t in;
    CHECK_EQ(avr_decode(w1, w2, &in), AVR_OK);
    CHECK_EQ(in.opcode, op);
    CHECK_EQ(in.words, words);
    CHECK_EQ(in.cycles, cycles);
}

static void spot_checks(void)
{
    avr_insn_t in;

    check_one(0x0000u, 0u, AVR_OP_NOP,   1u, 1u);
    check_one(0x9508u, 0u, AVR_OP_RET,   1u, 4u);
    check_one(0x9518u, 0u, AVR_OP_RETI,  1u, 4u);
    check_one(0x9588u, 0u, AVR_OP_SLEEP, 1u, 1u);
    check_one(0x9598u, 0u, AVR_OP_BREAK, 1u, 1u);
    check_one(0x95A8u, 0u, AVR_OP_WDR,   1u, 1u);
    check_one(0x95C8u, 0u, AVR_OP_LPM,   1u, 3u);
    check_one(0x9409u, 0u, AVR_OP_IJMP,  1u, 2u);
    check_one(0x9509u, 0u, AVR_OP_ICALL, 1u, 3u);

    /* add r16, r17 == 0000 11rd dddd rrrr, d=16, r=17 */
    CHECK_EQ(avr_decode(0x0F01u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_ADD);
    CHECK_EQ(in.d, 16u);
    CHECK_EQ(in.r, 17u);

    /* ldi r24, 0xAB == 1110 KKKK dddd KKKK */
    CHECK_EQ(avr_decode(0xEA8Bu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_LDI);
    CHECK_EQ(in.d, 24u);
    CHECK_EQ(in.K, 0xABu);

    /* movw r30:r31, r24:r25 -- fields name pairs */
    CHECK_EQ(avr_decode(0x01FCu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_MOVW);
    CHECK_EQ(in.d, 30u);
    CHECK_EQ(in.r, 24u);

    /* adiw r24, 1 == 1001 0110 KKdd KKKK */
    CHECK_EQ(avr_decode(0x9601u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_ADIW);
    CHECK_EQ(in.d, 24u);
    CHECK_EQ(in.K, 1u);
    CHECK_EQ(in.cycles, 2u);

    /* sbiw r30, 63 -- top of both fields */
    CHECK_EQ(avr_decode(0x97FFu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_SBIW);
    CHECK_EQ(in.d, 30u);
    CHECK_EQ(in.K, 63u);

    /* sbi 0x05, 3 / cbi / sbic / sbis all share 1001 10xx */
    CHECK_EQ(avr_decode(0x9A2Bu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_SBI);
    CHECK_EQ(in.A, 5u);
    CHECK_EQ(in.b, 3u);
    CHECK_EQ(avr_decode(0x982Bu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_CBI);
    CHECK_EQ(avr_decode(0x992Bu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_SBIC);
    CHECK_EQ(avr_decode(0x9B2Bu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_SBIS);

    /* in r16, 0x3F (SREG) and out 0x3F, r16 */
    CHECK_EQ(avr_decode(0xB70Fu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_IN);
    CHECK_EQ(in.d, 16u);
    CHECK_EQ(in.A, 0x3Fu);
    CHECK_EQ(avr_decode(0xBF0Fu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_OUT);
    CHECK_EQ(in.r, 16u);
    CHECK_EQ(in.A, 0x3Fu);

    /* jmp 0x0100 (word address 0x80) */
    CHECK_EQ(avr_decode(0x940Cu, 0x0080u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_JMP);
    CHECK_EQ(in.words, 2u);
    CHECK_EQ(in.k, 0x80);

    /* call 0x1234 */
    CHECK_EQ(avr_decode(0x940Eu, 0x1234u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_CALL);
    CHECK_EQ(in.k, 0x1234);

    /* lds r20, 0x0100 and sts 0x0100, r20 */
    CHECK_EQ(avr_decode(0x9140u, 0x0100u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_LDS);
    CHECK_EQ(in.d, 20u);
    CHECK_EQ(in.k, 0x0100);
    CHECK_EQ(avr_decode(0x9340u, 0x0100u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_STS);
    CHECK_EQ(in.r, 20u);

    /* rjmp .-2 is the classic self-loop: 1100 1111 1111 1111 */
    CHECK_EQ(avr_decode(0xCFFFu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_RJMP);
    CHECK_EQ(in.k, -1);

    /* brne .+4 == brbc 1, 2 */
    CHECK_EQ(avr_decode(0xF411u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_BRBC);
    CHECK_EQ(in.s, 1u);
    CHECK_EQ(in.k, 2);

    /* breq .-8 == brbs 1, -4 */
    CHECK_EQ(avr_decode(0xF3E1u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_BRBS);
    CHECK_EQ(in.s, 1u);
    CHECK_EQ(in.k, -4);

    /* sei == bset 7, cli == bclr 7 */
    CHECK_EQ(avr_decode(0x9478u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_BSET);
    CHECK_EQ(in.s, 7u);
    CHECK_EQ(avr_decode(0x94F8u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_BCLR);
    CHECK_EQ(in.s, 7u);

    /* ldd r24, Y+7 and std Z+7, r24 */
    CHECK_EQ(avr_decode(0x818Fu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_LDD_Y);
    CHECK_EQ(in.d, 24u);
    CHECK_EQ(in.q, 7u);
    CHECK_EQ(avr_decode(0x8387u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_STD_Z);
    CHECK_EQ(in.r, 24u);
    CHECK_EQ(in.q, 7u);

    /* q is scattered across bits 13, 11, 10 and 2..0; 63 exercises all of it */
    CHECK_EQ(avr_decode(0xAD8Fu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_LDD_Y);
    CHECK_EQ(in.q, 63u);

    /* q == 0 is the plain LD/ST form */
    CHECK_EQ(avr_decode(0x8188u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_LDD_Y);
    CHECK_EQ(in.q, 0u);

    /* push r5 / pop r5 */
    CHECK_EQ(avr_decode(0x925Fu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_PUSH);
    CHECK_EQ(in.r, 5u);
    CHECK_EQ(avr_decode(0x905Fu, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_POP);
    CHECK_EQ(in.d, 5u);

    /* mul r16, r17 */
    CHECK_EQ(avr_decode(0x9F01u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_MUL);
    CHECK_EQ(in.d, 16u);
    CHECK_EQ(in.r, 17u);

    /* muls/mulsu/fmul family all live under 0x02xx and 0x03xx */
    CHECK_EQ(avr_decode(0x0201u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_MULS);
    CHECK_EQ(avr_decode(0x0301u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_MULSU);
    CHECK_EQ(avr_decode(0x0309u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_FMUL);
    CHECK_EQ(avr_decode(0x0381u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_FMULS);
    CHECK_EQ(avr_decode(0x0389u, 0u, &in), AVR_OK);
    CHECK_EQ(in.opcode, AVR_OP_FMULSU);
}

static void rejects_other_parts(void)
{
    avr_insn_t in;

    /* ELPM needs RAMPZ, which the 328P does not have. */
    CHECK_EQ(avr_decode(0x95D8u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x9006u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x9007u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    /* EIJMP and EICALL need EIND. */
    CHECK_EQ(avr_decode(0x9419u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x9519u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    /* SPM Z+ is not on this part, but plain SPM is. */
    CHECK_EQ(avr_decode(0x95F8u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x95E8u, 0u, &in), AVR_OK);
    /* XCH, LAS, LAC, LAT are XMEGA only. */
    CHECK_EQ(avr_decode(0x9204u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x9205u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x9206u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(avr_decode(0x9207u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    /* DES is XMEGA only. */
    CHECK_EQ(avr_decode(0x940Bu, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
}

static void null_and_mnemonics(void)
{
    avr_insn_t in;

    CHECK_EQ(avr_decode(0x0000u, 0u, NULL), AVR_ERR_NULL_ARG);

    /* Failure still leaves a usable struct behind. */
    memset(&in, 0xAA, sizeof(in));
    CHECK_EQ(avr_decode(0x95D8u, 0u, &in), AVR_ERR_ILLEGAL_OPCODE);
    CHECK_EQ(in.opcode, AVR_OP_INVALID);
    CHECK_EQ(in.words, 1u);
    CHECK_EQ(in.d, 0u);

    CHECK(avr_opcode_mnemonic(AVR_OP_ADD)[0] == 'a');
    CHECK(avr_opcode_mnemonic(AVR_OP_COUNT)[0] == '?');
    CHECK(avr_opcode_mnemonic((avr_opcode_t)9999)[0] == '?');
    for (int i = 0; i < (int)AVR_OP_COUNT; i++) {
        CHECK(avr_opcode_mnemonic((avr_opcode_t)i) != NULL);
    }
}

int main(void)
{
    sweep_all_words();
    spot_checks();
    rejects_other_parts();
    null_and_mnemonics();
    TEST_MAIN_END();
}

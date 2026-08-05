#include "avrcore/atmega328p.h"
#include "harness.h"

static avr_t machine;

static uint8_t step_once(void)
{
    uint8_t cycles = 0u;
    CHECK_EQ(avr_step(&machine, &cycles), AVR_OK);
    return cycles;
}

static void run(const uint16_t *words, size_t n, size_t steps)
{
    load_words(&machine, words, n);
    for (size_t i = 0u; i < steps; i++) {
        (void)step_once();
    }
}

static void test_arithmetic(void)
{
    /* ldi r16,0x0F ; ldi r17,0x01 ; add r16,r17 */
    static const uint16_t prog[] = { 0xE00Fu, 0xE011u, 0x0F01u };

    run(prog, 3u, 3u);
    CHECK_EQ(machine.r[16], 0x10u);
    CHECK(avr_sreg_get_h(&machine)); /* 0x0F + 0x01 carries out of bit 3 */
    CHECK(!avr_sreg_get_c(&machine));
    CHECK(!avr_sreg_get_z(&machine));
}

static void test_carry_chain(void)
{
    /* ldi r16,0xFF ; ldi r17,0x01 ; add r16,r17 ; adc r18,r18 */
    static const uint16_t prog[] = { 0xEF0Fu, 0xE011u, 0x0F01u, 0x1F22u };

    run(prog, 4u, 3u);
    CHECK_EQ(machine.r[16], 0x00u);
    CHECK(avr_sreg_get_z(&machine));
    CHECK(avr_sreg_get_c(&machine));

    (void)step_once(); /* adc r18,r18 -- clears Z again, which is the point */
    CHECK_EQ(machine.r[18], 0x01u);
    CHECK(!avr_sreg_get_z(&machine));
}

static void test_stack(void)
{
    /* ldi r16,0xAB ; push r16 ; ldi r16,0x00 ; pop r17 */
    static const uint16_t prog[] = { 0xEA0Bu, 0x930Fu, 0xE000u, 0x911Fu };
    const uint16_t sp_before = AVR_RAMEND;

    load_words(&machine, prog, 4u);
    (void)step_once();
    CHECK_EQ(step_once(), 2u); /* push costs 2 */
    CHECK_EQ(machine.sp, sp_before - 1u);
    (void)step_once();
    CHECK_EQ(step_once(), 2u);
    CHECK_EQ(machine.r[17], 0xABu);
    CHECK_EQ(machine.sp, sp_before);
}

static void test_call_and_ret(void)
{
    /* rcall +2 ; rjmp .-2(self) ; ret */
    static const uint16_t prog[] = { 0xD001u, 0xCFFFu, 0x9508u };

    load_words(&machine, prog, 3u);
    CHECK_EQ(step_once(), 3u); /* rcall is 3 cycles on this part */
    CHECK_EQ(machine.pc, 2u);
    CHECK_EQ(machine.sp, AVR_RAMEND - 2u); /* a 16-bit PC takes two bytes */

    CHECK_EQ(step_once(), 4u); /* ret is 4 */
    CHECK_EQ(machine.pc, 1u);
    CHECK_EQ(machine.sp, AVR_RAMEND);
}

static void test_branch_cost(void)
{
    /* ldi r16,0 ; tst r16 ; breq .+4 ; nop ; nop
     * The displacement is in bytes but encoded in words, so k=2 lands at
     * word 5, not word 4. */
    static const uint16_t prog[] = { 0xE000u, 0x2300u, 0xF011u, 0x0000u, 0x0000u };

    load_words(&machine, prog, 5u);
    (void)step_once();
    (void)step_once();
    CHECK(avr_sreg_get_z(&machine));
    CHECK_EQ(step_once(), 2u); /* taken branch costs 2 */
    CHECK_EQ(machine.pc, 5u);

    {
        static const uint16_t prog2[] = { 0xE001u, 0x2300u, 0xF011u };
        load_words(&machine, prog2, 3u);
        (void)step_once();
        (void)step_once();
        CHECK_EQ(step_once(), 1u); /* untaken branch costs 1 */
        CHECK_EQ(machine.pc, 3u);
    }
}

/* A skip over a 32-bit instruction costs one more cycle than over a 16-bit
 * one, which is the detail that makes cycle counts drift if it is missed. */
static void test_skip_widths(void)
{
    /* ldi r16,0 ; sbrs r16,0 -- bit is clear so nothing is skipped */
    static const uint16_t prog[] = { 0xE000u, 0xFF00u, 0x0000u };

    load_words(&machine, prog, 3u);
    (void)step_once();
    CHECK_EQ(step_once(), 1u);
    CHECK_EQ(machine.pc, 2u);

    {
        /* sbrc r16,0 with bit clear skips the following 1-word nop */
        static const uint16_t p2[] = { 0xE000u, 0xFD00u, 0x0000u };
        load_words(&machine, p2, 3u);
        (void)step_once();
        CHECK_EQ(step_once(), 2u);
        CHECK_EQ(machine.pc, 3u);
    }
    {
        /* same skip, but over a 2-word lds -> 3 cycles */
        static const uint16_t p3[] = { 0xE000u, 0xFD00u, 0x9140u, 0x0100u };
        load_words(&machine, p3, 4u);
        (void)step_once();
        CHECK_EQ(step_once(), 3u);
        CHECK_EQ(machine.pc, 4u);
    }
}

static void test_load_store(void)
{
    /* ldi r16,0x5A ; ldi r26,0x00 ; ldi r27,0x02 ; st X+,r16 ; ld r17,-X */
    static const uint16_t prog[] = {
        0xE50Au, 0xE0A0u, 0xE0B2u, 0x930Du, 0x911Eu
    };

    load_words(&machine, prog, 5u);
    for (int i = 0; i < 4; i++) { (void)step_once(); }
    CHECK_EQ(machine.sram[0x0200u - AVR_SRAM_BASE], 0x5Au);
    CHECK_EQ(avr_get_x(&machine), 0x0201u);
    (void)step_once();
    CHECK_EQ(machine.r[17], 0x5Au);
    CHECK_EQ(avr_get_x(&machine), 0x0200u);
}

static void test_lpm(void)
{
    /* ldi r30,8 ; ldi r31,0 ; lpm r16,Z+ ; lpm r17,Z, with 0xBEEF at word 4.
     * Z is a BYTE address into flash, so 8 selects word 4. */
    static const uint16_t prog[] = { 0xE0E8u, 0xE0F0u, 0x9105u, 0x9114u, 0xBEEFu };

    load_words(&machine, prog, 5u);
    (void)step_once();
    (void)step_once();
    CHECK_EQ(step_once(), 3u);
    CHECK_EQ(machine.r[16], 0xEFu); /* low byte first */
    CHECK_EQ(avr_get_z(&machine), 9u);
    (void)step_once();
    CHECK_EQ(machine.r[17], 0xBEu);
}

static void test_io_via_in_out(void)
{
    /* ldi r16,0xFF ; out 0x04(DDRB),r16 ; ldi r16,0x55 ; out 0x05(PORTB),r16
     * ; in r17,0x03 (PINB) */
    static const uint16_t prog[] = {
        0xEF0Fu, 0xB904u, 0xE505u, 0xB905u, 0xB113u
    };

    run(prog, 5u, 5u);
    CHECK_EQ(machine.port[AVR_PORT_B].ddr, 0xFFu);
    CHECK_EQ(machine.port[AVR_PORT_B].port, 0x55u);
    CHECK_EQ(machine.r[17], 0x55u); /* output pins read back their own latch */
}

static void test_sbi_cbi(void)
{
    /* sbi 0x04,3 ; sbi 0x05,3 ; cbi 0x05,3 */
    static const uint16_t prog[] = { 0x9A23u, 0x9A2Bu, 0x982Bu };

    load_words(&machine, prog, 3u);
    CHECK_EQ(step_once(), 2u);
    CHECK_EQ(machine.port[AVR_PORT_B].ddr, 0x08u);
    (void)step_once();
    CHECK_EQ(machine.port[AVR_PORT_B].port, 0x08u);
    (void)step_once();
    CHECK_EQ(machine.port[AVR_PORT_B].port, 0x00u);
}

static void test_multiply(void)
{
    /* ldi r16,200 ; ldi r17,3 ; mul r16,r17 -> 600 = 0x0258 */
    static const uint16_t prog[] = { 0xEC08u, 0xE013u, 0x9F01u };

    load_words(&machine, prog, 3u);
    (void)step_once();
    (void)step_once();
    CHECK_EQ(step_once(), 2u);
    CHECK_EQ(machine.r[0], 0x58u);
    CHECK_EQ(machine.r[1], 0x02u);
    CHECK(!avr_sreg_get_c(&machine));
    CHECK(!avr_sreg_get_z(&machine));

    /* muls r16,r17 with -2 * 3 = -6 */
    {
        static const uint16_t p2[] = { 0xEF0Eu, 0xE013u, 0x0201u };
        load_words(&machine, p2, 3u);
        (void)step_once();
        (void)step_once();
        (void)step_once();
        CHECK_EQ((int16_t)((uint16_t)machine.r[0] | ((uint16_t)machine.r[1] << 8)), -6);
    }
}

static void test_illegal_opcode_halts(void)
{
    static const uint16_t prog[] = { 0x95D8u }; /* ELPM, not on this part */
    uint8_t cycles = 0u;

    load_words(&machine, prog, 1u);
    CHECK_EQ(avr_step(&machine, &cycles), AVR_ERR_ILLEGAL_OPCODE);
    CHECK(machine.halted);
    CHECK_EQ(machine.warnings.illegal_opcode, 1u);
    CHECK_EQ(avr_step(&machine, &cycles), AVR_ERR_HALTED);

    (void)avr_reset(&machine);
    CHECK(!machine.halted);
}

static void test_run_cycles_never_splits_an_instruction(void)
{
    static const uint16_t prog[] = { 0x9508u, 0x9508u, 0x9508u }; /* ret, 4 cycles each */

    load_words(&machine, prog, 3u);
    CHECK_EQ(avr_run_cycles(&machine, 1u), AVR_OK);
    CHECK_EQ(machine.cycles, 4u); /* overshoots rather than stopping mid-way */

    CHECK_EQ(avr_run_cycles(&machine, 10u), AVR_OK);
    CHECK(machine.cycles >= 14u);
    CHECK_EQ(avr_run_cycles(NULL, 1u), AVR_ERR_NULL_ARG);
}

int main(void)
{
    test_arithmetic();
    test_carry_chain();
    test_stack();
    test_call_and_ret();
    test_branch_cost();
    test_skip_widths();
    test_load_store();
    test_lpm();
    test_io_via_in_out();
    test_sbi_cbi();
    test_multiply();
    test_illegal_opcode_halts();
    test_run_cycles_never_splits_an_instruction();
    TEST_MAIN_END();
}

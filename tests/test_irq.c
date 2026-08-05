#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "harness.h"

static avr_t machine;

static void test_priority_is_vector_order(void)
{
    (void)avr_init(&machine);

    /* Enable both timer0 overflow and INT0, flag both. INT0 sits at a lower
     * vector address, so it wins. 7810D 11.1. */
    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    avr_mem_write8(&machine, AVR_REG_EIMSK, 0x01u);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);
    avr_irq_raise(&machine, AVR_IRQ_INT0);

    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_INT0);

    avr_irq_clear(&machine, AVR_IRQ_INT0);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_TIMER0_OVF);
}

static void test_pending_needs_both_flag_and_mask(void)
{
    (void)avr_init(&machine);

    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_COUNT); /* flagged, not enabled */

    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_TIMER0_OVF);

    /* Masking it while pending makes it stop being pending, with no bookkeeping
     * on our side -- the point of deriving rather than storing. */
    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x00u);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_COUNT);
}

static void test_vector_addresses(void)
{
    CHECK_EQ(AVR_IRQ_VECTOR_WORD(AVR_IRQ_RESET), 0x0000u);
    CHECK_EQ(AVR_IRQ_VECTOR_WORD(AVR_IRQ_INT0), 0x0002u);
    CHECK_EQ(AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF), 0x0020u);
    CHECK_EQ(AVR_IRQ_VECTOR_WORD(AVR_IRQ_USART_RX), 0x0024u);
    CHECK_EQ(AVR_IRQ_VECTOR_WORD(AVR_IRQ_SPM_READY), 0x0032u);
    CHECK_EQ((int)AVR_IRQ_COUNT, 26);
}

static void test_entry_pushes_pc_and_clears_i(void)
{
    uint8_t cost;

    (void)avr_init(&machine);
    machine.pc = 0x0123u;
    avr_sreg_set_i(&machine, true);
    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);

    cost = avr_irq_enter(&machine, AVR_IRQ_TIMER0_OVF);

    CHECK_EQ(cost, 4u); /* 7810D 11.7.1 */
    CHECK_EQ(machine.pc, AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF));
    CHECK(!avr_sreg_get_i(&machine));
    CHECK_EQ(machine.sp, AVR_RAMEND - 2u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF)); /* cleared on entry */
    CHECK_EQ(machine.sram[AVR_RAMEND - AVR_SRAM_BASE], 0x23u);
    CHECK_EQ(machine.sram[AVR_RAMEND - 1u - AVR_SRAM_BASE], 0x01u);
}

/* RXC0 means "a byte is waiting", not "an event happened", so entering the
 * handler must not clear it -- only reading UDR0 does. 7810D 20.11.2. */
static void test_level_sources_survive_entry(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_UCSR0B, 0x80u);
    avr_irq_raise(&machine, AVR_IRQ_USART_RX);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_USART_RX));

    (void)avr_irq_enter(&machine, AVR_IRQ_USART_RX);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_USART_RX));
}

/* EE READY has no flag bit: it is pending whenever EEPE is clear. */
static void test_level_driven_ee_ready(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_EECR, 0x08u); /* EERIE */
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_EE_READY);

    /* EEPE cannot be set on its own -- EEMPE has to be set first, or the
     * hardware ignores the write entirely (7810D 8.6.3). */
    avr_mem_write8(&machine, AVR_REG_EECR, 0x0Au); /* EERIE | EEPE alone */
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_EE_READY); /* still idle */

    avr_mem_write8(&machine, AVR_REG_EECR, 0x0Cu); /* EERIE | EEMPE */
    avr_mem_write8(&machine, AVR_REG_EECR, 0x0Au); /* EERIE | EEPE, now valid */
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_COUNT); /* busy, so not ready */
}

/*
 * The one-instruction rule: after SEI the very next instruction must execute
 * before any interrupt is taken. avrcore watches the I transition rather than
 * special-casing SEI, so `out 0x3f, r16` gets the same treatment.
 */
static void test_one_instruction_rule(void)
{
    /* sei ; nop ; rjmp .-2 */
    static const uint16_t prog[] = { 0x9478u, 0x0000u, 0xCFFFu };

    load_words(&machine, prog, 3u);
    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);

    (void)avr_step(&machine, NULL); /* sei */
    CHECK(avr_sreg_get_i(&machine));
    CHECK(machine.irq_inhibit);
    CHECK_EQ(machine.pc, 1u);

    (void)avr_step(&machine, NULL); /* the nop runs, no vector yet */
    CHECK_EQ(machine.pc, 2u);
    CHECK(!machine.irq_inhibit);

    (void)avr_step(&machine, NULL); /* now the interrupt is taken */
    CHECK_EQ(machine.pc, AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF));
}

static void test_rule_applies_to_out_sreg(void)
{
    /* ldi r16,0x80 ; out 0x3f,r16 ; nop ; rjmp .-2 */
    static const uint16_t prog[] = { 0xE800u, 0xBF0Fu, 0x0000u, 0xCFFFu };

    load_words(&machine, prog, 4u);
    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);

    (void)avr_step(&machine, NULL); /* ldi */
    (void)avr_step(&machine, NULL); /* out to SREG sets I */
    CHECK(avr_sreg_get_i(&machine));
    CHECK(machine.irq_inhibit);

    (void)avr_step(&machine, NULL); /* nop still runs first */
    CHECK_EQ(machine.pc, 3u);
    (void)avr_step(&machine, NULL);
    CHECK_EQ(machine.pc, AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF));
}

static void test_reti_sets_i(void)
{
    /* reti at word 0, with a return address of 5 already on the stack */
    static const uint16_t prog[] = { 0x9518u };

    load_words(&machine, prog, 1u);
    machine.sram[AVR_RAMEND - AVR_SRAM_BASE]      = 0x05u;
    machine.sram[AVR_RAMEND - 1u - AVR_SRAM_BASE] = 0x00u;
    machine.sp = AVR_RAMEND - 2u;

    CHECK(!avr_sreg_get_i(&machine));
    (void)avr_step(&machine, NULL);
    CHECK(avr_sreg_get_i(&machine));
    CHECK_EQ(machine.pc, 5u);
    CHECK(machine.irq_inhibit); /* RETI gets the one-instruction rule too */
}

/* 7810D 10.11.1: SLEEP is a NOP unless SMCR.SE is set; an enabled interrupt
 * wakes the part. */
static void test_sleep_and_wake(void)
{
    static const uint16_t prog[] = { 0x9588u, 0x0000u };

    load_words(&machine, prog, 2u);
    (void)avr_step(&machine, NULL);
    CHECK(!machine.sleeping); /* SE clear, so it was just a nop */

    load_words(&machine, prog, 2u);
    avr_mem_write8(&machine, AVR_REG_SMCR, 0x01u);
    avr_sreg_set_i(&machine, true);
    (void)avr_step(&machine, NULL);
    CHECK(machine.sleeping);

    /* Clock keeps running while asleep. */
    {
        const uint64_t before = machine.cycles;
        (void)avr_step(&machine, NULL);
        CHECK_EQ(machine.cycles, before + 1u);
        CHECK(machine.sleeping);
    }

    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);
    (void)avr_step(&machine, NULL);
    CHECK(!machine.sleeping);
    CHECK_EQ(machine.pc, AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF));
}

static void test_full_dispatch_latency(void)
{
    /* Vector table: jmp 0x40 at the timer0 overflow vector. The documented
     * latency is 4 cycles of entry plus 3 for the JMP sitting there. */
    static const uint16_t prog[] = { 0x0000u };

    load_words(&machine, prog, 1u);
    machine.flash[AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF)]      = 0x940Cu;
    machine.flash[AVR_IRQ_VECTOR_WORD(AVR_IRQ_TIMER0_OVF) + 1u] = 0x0040u;

    avr_sreg_set_i(&machine, true);
    avr_mem_write8(&machine, AVR_REG_TIMSK0, 0x01u);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);

    {
        uint8_t entry = 0u, jump = 0u;
        (void)avr_step(&machine, &entry);
        CHECK_EQ(entry, 4u);
        (void)avr_step(&machine, &jump);
        CHECK_EQ(jump, 3u);
        CHECK_EQ(entry + jump, 7u);
        CHECK_EQ(machine.pc, 0x40u);
    }
}

int main(void)
{
    test_priority_is_vector_order();
    test_pending_needs_both_flag_and_mask();
    test_vector_addresses();
    test_entry_pushes_pc_and_clears_i();
    test_level_sources_survive_entry();
    test_level_driven_ee_ready();
    test_one_instruction_rule();
    test_rule_applies_to_out_sreg();
    test_reti_sets_i();
    test_sleep_and_wake();
    test_full_dispatch_latency();
    TEST_MAIN_END();
}

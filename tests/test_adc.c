#include <string.h>

#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "harness.h"

static avr_t machine;

static void idle(uint64_t cycles)
{
    memset(machine.flash, 0, sizeof(machine.flash));
    (void)avr_run_cycles(&machine, cycles);
}

/* Pin n reads 100 * (n + 1), and the last channel asked for is kept. */
typedef struct {
    uint8_t  last_channel;
    unsigned calls;
    uint16_t force; /* nonzero: answer this instead */
} pins_t;

static uint16_t pins_sample(void *ctx, uint8_t channel)
{
    pins_t *p = (pins_t *)ctx;
    p->last_channel = channel;
    p->calls++;
    return (p->force != 0u) ? p->force : (uint16_t)(100u * (channel + 1u));
}

#define ADEN  (1u << AVR_ADCSRA_ADEN)
#define ADSC  (1u << AVR_ADCSRA_ADSC)
#define ADIF  (1u << AVR_ADCSRA_ADIF)
#define ADIE  (1u << AVR_ADCSRA_ADIE)
#define PS128 0x07u

static bool converting(void)
{
    return (avr_mem_read8(&machine, AVR_REG_ADCSRA) & ADSC) != 0u;
}

static uint16_t result(void)
{
    const uint8_t lo = avr_mem_read8(&machine, AVR_REG_ADCL); /* ADCL first */
    const uint8_t hi = avr_mem_read8(&machine, AVR_REG_ADCH);
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}

static void start(void)
{
    avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADEN | ADSC | PS128));
}

/* Table 24-1: 25 ADC clocks for the first conversion, 13 after; prescaler 128
 * makes that 3200 and 1664 CPU cycles. */
static void test_conversion_time_at_prescaler_128(void)
{
    pins_t pins = { 0u, 0u, 0u };

    (void)avr_init(&machine);
    avr_adc_on_sample(&machine, pins_sample, &pins);
    avr_mem_write8(&machine, AVR_REG_ADMUX, 0x02u);
    start();
    CHECK(converting());

    idle(3199u);
    CHECK(converting());
    CHECK_EQ(pins.calls, 0u);
    idle(1u);
    CHECK(!converting());
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_ADC));
    CHECK_EQ(pins.last_channel, 2u);
    CHECK_EQ(result(), 300u);

    start();
    idle(1663u);
    CHECK(converting());
    idle(1u);
    CHECK(!converting());
}

static void test_prescalers(void)
{
    static const uint32_t div[8] = { 2u, 2u, 4u, 8u, 16u, 32u, 64u, 128u };

    for (uint8_t ps = 0u; ps < 8u; ps++) {
        (void)avr_init(&machine);
        avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADEN | ps));
        avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADEN | ADSC | ps));
        idle(25u * div[ps] - 1u);
        CHECK(converting());
        idle(1u);
        CHECK(!converting());
    }
}

/* Switching off and on again makes the next one a first conversion again. */
static void test_reenabling_makes_a_first_conversion(void)
{
    (void)avr_init(&machine);
    start();
    idle(3200u);
    avr_mem_write8(&machine, AVR_REG_ADCSRA, PS128);
    start();
    idle(1664u);
    CHECK(converting()); /* 25 clocks, not 13 */
    idle(3200u - 1664u);
    CHECK(!converting());
}

static void test_switching_off_ends_a_conversion(void)
{
    pins_t pins = { 0u, 0u, 0u };

    (void)avr_init(&machine);
    avr_adc_on_sample(&machine, pins_sample, &pins);
    start();
    idle(100u);
    avr_mem_write8(&machine, AVR_REG_ADCSRA, PS128);
    CHECK(!converting());
    idle(5000u);
    CHECK_EQ(pins.calls, 0u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_ADC));
}

static void test_adsc_needs_aden(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADSC | PS128));
    CHECK(!converting());
    idle(5000u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_ADC));
}

static void test_adlar_layout(void)
{
    pins_t pins = { 0u, 0u, 0x2A7u }; /* 10 1010 0111 */

    (void)avr_init(&machine);
    avr_adc_on_sample(&machine, pins_sample, &pins);

    start();
    idle(3200u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCL), 0xA7u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCH), 0x02u);

    avr_mem_write8(&machine, AVR_REG_ADMUX, 1u << AVR_ADMUX_ADLAR);
    start();
    idle(1664u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCL), 0xC0u); /* the two low bits on top */
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCH), 0xA9u); /* the eight high bits */
}

static void test_internal_channels_and_clamping(void)
{
    pins_t pins = { 0u, 0u, 5000u };

    (void)avr_init(&machine);
    avr_adc_on_sample(&machine, pins_sample, &pins);

    avr_mem_write8(&machine, AVR_REG_ADMUX, 0x0Eu); /* bandgap */
    start();
    idle(3200u);
    CHECK_EQ(result(), 225u);

    avr_mem_write8(&machine, AVR_REG_ADMUX, 0x0Fu); /* ground */
    start();
    idle(1664u);
    CHECK_EQ(result(), 0u);
    CHECK_EQ(pins.calls, 0u); /* neither asked the host */

    avr_mem_write8(&machine, AVR_REG_ADMUX, 0x01u);
    start();
    idle(1664u);
    CHECK_EQ(result(), 1023u); /* the host's 5000 clamped */

    avr_adc_on_sample(&machine, NULL, NULL);
    start();
    idle(1664u);
    CHECK_EQ(result(), 0u);
}

/* ADIF is a flag: a written one clears it, a written zero leaves it alone. */
static void test_adif_handling(void)
{
    (void)avr_init(&machine);
    start();
    idle(3200u);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_ADC));

    avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADEN | PS128)); /* ADIF written 0 */
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_ADC));

    avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADEN | ADIF | PS128));
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_ADC));
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCSRA), ADEN | PS128);
}

static void test_interrupt_with_adie(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_ADCSRA, (uint8_t)(ADEN | ADSC | ADIE | PS128));
    idle(3200u);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_ADC);

    /* Entering the vector clears ADIF (24.9.2). */
    avr_sreg_set_i(&machine, true);
    idle(1u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_ADC));
}

/* 24.9.3: after ADCL is read, ADCL/ADCH stay as they are until ADCH is read;
 * a conversion that ends in between is lost. */
static void test_adcl_locks_until_adch(void)
{
    pins_t pins = { 0u, 0u, 0x111u };

    (void)avr_init(&machine);
    avr_adc_on_sample(&machine, pins_sample, &pins);
    start();
    idle(3200u);

    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCL), 0x11u);
    pins.force = 0x222u;
    start();
    idle(1664u);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_ADC)); /* it did finish */
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_ADCH), 0x01u); /* still the old result */

    /* Unlocked now: the next one comes through. */
    start();
    idle(1664u);
    CHECK_EQ(result(), 0x222u);
}

static void test_result_registers_are_read_only(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_ADCL, 0x55u);
    avr_mem_write8(&machine, AVR_REG_ADCH, 0x02u);
    CHECK_EQ(result(), 0u);
}

int main(void)
{
    test_conversion_time_at_prescaler_128();
    test_prescalers();
    test_reenabling_makes_a_first_conversion();
    test_switching_off_ends_a_conversion();
    test_adsc_needs_aden();
    test_adlar_layout();
    test_internal_channels_and_clamping();
    test_adif_handling();
    test_interrupt_with_adie();
    test_adcl_locks_until_adch();
    test_result_registers_are_read_only();
    TEST_MAIN_END();
}

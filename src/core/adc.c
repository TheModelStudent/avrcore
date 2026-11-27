#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "internal.h"

/*
 * ADC, single conversions (24). Setting ADSC with ADEN on starts one; it takes
 * 13 ADC clocks, or 25 for the first one after ADEN goes up (Table 24-1), and
 * the ADC clock is the CPU clock divided by ADPS2:0. At the end the host is
 * asked what the pin reads, the result lands in ADCL/ADCH (left adjusted if
 * ADLAR says so), ADSC drops and ADIF goes up.
 *
 * The voltage reference isn't modelled: the host answers in counts, already
 * relative to whatever reference the firmware meant. Channel 14 is the 1.1 V
 * bandgap measured against a 5 V AVcc (225), channel 15 is ground.
 *
 * Not modelled: auto-triggering and free running (ADATE is stored and
 * ignored), the noise reduction sleep mode, and the sample-and-hold timing
 * inside a conversion. The result is whatever the pin reads at the end.
 */

#define ADC_MAX         1023u
#define ADC_BANDGAP     225u   /* 1.1 V * 1024 / 5 V */
#define ADC_CH_BANDGAP  14u
#define ADC_CH_GROUND   15u

static const uint8_t adps_div[8] = { 2u, 2u, 4u, 8u, 16u, 32u, 64u, 128u };

static uint16_t sample(avr_t *a, uint8_t channel)
{
    uint16_t value;

    if (channel == ADC_CH_BANDGAP) {
        return ADC_BANDGAP;
    }
    if (channel == ADC_CH_GROUND || a->adc_sample == NULL) {
        return 0u;
    }
    value = a->adc_sample(a->adc_sample_ctx, channel);
    return (value > ADC_MAX) ? (uint16_t)ADC_MAX : value;
}

void avr_adc_reset(avr_t *a)
{
    a->adc.converting = false;
    a->adc.countdown  = 0u;
    a->adc.first      = false;
    a->adc.locked     = false;
}

void avr_adc_tick(avr_t *a, uint8_t cycles)
{
    avr_adc_t *c = &a->adc;
    uint16_t   result;

    if (!c->converting) {
        return;
    }
    if (c->countdown > cycles) {
        c->countdown -= cycles;
        return;
    }

    c->countdown  = 0u;
    c->converting = false;
    result = sample(a, (uint8_t)(avr_io_peek(a, AVR_REG_ADMUX) & 0x0Fu));

    // 24.9.3: once ADCL has been read, the data register is frozen until ADCH
    // is read, and a conversion that ends in between is lost.
    if (!c->locked) {
        if (avr_io_bit(a, AVR_REG_ADMUX, AVR_ADMUX_ADLAR)) {
            avr_io_poke(a, AVR_REG_ADCH, (uint8_t)(result >> 2));
            avr_io_poke(a, AVR_REG_ADCL, (uint8_t)((result & 0x03u) << 6));
        } else {
            avr_io_poke(a, AVR_REG_ADCH, (uint8_t)(result >> 8));
            avr_io_poke(a, AVR_REG_ADCL, (uint8_t)(result & 0xFFu));
        }
    }
    avr_io_set_bit(a, AVR_REG_ADCSRA, AVR_ADCSRA_ADSC, false);
    avr_irq_raise(a, AVR_IRQ_ADC); /* sets ADIF; taken if ADIE is on */
}

bool avr_adc_io_read(avr_t *a, uint16_t addr, uint8_t *out)
{
    if (addr == AVR_REG_ADCL) {
        a->adc.locked = true;
        *out = avr_io_peek(a, AVR_REG_ADCL);
        return true;
    }
    if (addr == AVR_REG_ADCH) {
        a->adc.locked = false;
        *out = avr_io_peek(a, AVR_REG_ADCH);
        return true;
    }
    return false;
}

bool avr_adc_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    avr_adc_t *c = &a->adc;
    uint8_t    old, stored;
    bool       enabled;

    if (addr == AVR_REG_ADCL || addr == AVR_REG_ADCH) {
        return true; /* read-only */
    }
    if (addr != AVR_REG_ADCSRA) {
        return false;
    }

    old     = avr_io_peek(a, AVR_REG_ADCSRA);
    enabled = avr_bit(value, AVR_ADCSRA_ADEN);

    if (!enabled) {
        c->converting = false; /* switching the ADC off ends a conversion */
    } else if (!avr_bit(old, AVR_ADCSRA_ADEN)) {
        c->first = true;
    }

    // ADSC can only be set; a written zero doesn't stop a conversion.
    if (enabled && avr_bit(value, AVR_ADCSRA_ADSC) && !c->converting) {
        const uint32_t clocks = c->first ? 25u : 13u;
        c->first      = false;
        c->converting = true;
        c->countdown  = clocks * adps_div[value & 0x07u];
    }

    // ADIF is a flag: a written one clears it, a written zero leaves it.
    stored = (uint8_t)(value & (uint8_t)~((1u << AVR_ADCSRA_ADIF) | (1u << AVR_ADCSRA_ADSC)));
    if (avr_bit(old, AVR_ADCSRA_ADIF) && !avr_bit(value, AVR_ADCSRA_ADIF)) {
        stored = (uint8_t)(stored | (1u << AVR_ADCSRA_ADIF));
    }
    if (c->converting) {
        stored = (uint8_t)(stored | (1u << AVR_ADCSRA_ADSC));
    }
    avr_io_poke(a, AVR_REG_ADCSRA, stored);
    return true;
}

void avr_adc_on_sample(avr_t *a, avr_adc_sample_fn fn, void *ctx)
{
    if (a == NULL) {
        return;
    }
    a->adc_sample     = fn;
    a->adc_sample_ctx = ctx;
}

#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "internal.h"

/* Indexed by CS2:0 (Table 15-9, Table 16-5). 0 is stopped; 6 and 7 select the
 * external T0/T1 pins, which mean nothing here, so they're stopped too. */
static const uint16_t clk_div[8] = { 0u, 1u, 8u, 64u, 256u, 1024u, 0u, 0u };

static bool prescaler_tick(const avr_t *a, uint8_t cs)
{
    const uint16_t div = clk_div[cs & 0x07u];
    return (div != 0u) && ((a->prescaler % div) == 0u);
}

/* ---------------------------------------------------------------- Timer0 */

// WGM02 sits in TCCR0B bit 3, WGM01:0 in TCCR0A (Table 15-8).
static uint8_t t0_mode(const avr_t *a)
{
    return (uint8_t)(((a->timer0.tccrb >> 1) & 0x04u) | (a->timer0.tccra & 0x03u));
}

static uint8_t t0_top(const avr_t *a, uint8_t mode)
{
    return (mode == 2u || mode == 5u || mode == 7u) ? a->timer0.ocra : 0xFFu;
}

static void t0_step(avr_t *a)
{
    avr_timer0_t *t    = &a->timer0;
    const uint8_t mode = t0_mode(a);
    const uint8_t top  = t0_top(a, mode);
    const bool    pc   = (mode == 1u || mode == 5u);
    const bool    fast = (mode == 3u || mode == 7u);

    if (pc) {
        if (t->counting_up) {
            if (t->tcnt >= top) {
                t->counting_up = false;
                t->ocra = t->ocra_buf; /* 15.7.3: OCR updates at TOP */
                t->ocrb = t->ocrb_buf;
                if (t->tcnt > 0u) { t->tcnt--; }
            } else {
                t->tcnt++;
            }
        } else if (t->tcnt == 0u) {
            t->counting_up = true;
            avr_irq_raise(a, AVR_IRQ_TIMER0_OVF); /* phase correct: TOV at BOTTOM */
            if (top > 0u) { t->tcnt++; }
        } else {
            t->tcnt--;
        }
    } else if (t->tcnt >= top) {
        t->tcnt = 0u;
        if (fast) {
            avr_irq_raise(a, AVR_IRQ_TIMER0_OVF); /* fast PWM: TOV at TOP */
            t->ocra = t->ocra_buf;
            t->ocrb = t->ocrb_buf;
        } else if (top == 0xFFu) {
            avr_irq_raise(a, AVR_IRQ_TIMER0_OVF); /* normal/CTC: TOV at MAX */
        }
    } else {
        t->tcnt++;
    }

    if (t->tcnt == t->ocra) { avr_irq_raise(a, AVR_IRQ_TIMER0_COMPA); }
    if (t->tcnt == t->ocrb) { avr_irq_raise(a, AVR_IRQ_TIMER0_COMPB); }
}

/* ---------------------------------------------------------------- Timer1 */

// Same idea as timer0 but four bits, split across TCCR1B 4:3 and TCCR1A 1:0.
static uint8_t t1_mode(const avr_t *a)
{
    return (uint8_t)(((a->timer1.tccrb >> 1) & 0x0Cu) | (a->timer1.tccra & 0x03u));
}

static uint16_t t1_top(const avr_t *a, uint8_t mode)
{
    switch (mode) {
    case 1u: case 5u:                     return 0x00FFu;
    case 2u: case 6u:                     return 0x01FFu;
    case 3u: case 7u:                     return 0x03FFu;
    case 4u: case 9u: case 11u: case 15u: return a->timer1.ocra;
    case 8u: case 10u: case 12u: case 14u: return a->timer1.icr;
    default:                              return 0xFFFFu;
    }
}

static bool t1_phase_correct(uint8_t mode)
{
    return mode == 1u || mode == 2u || mode == 3u ||
           mode == 8u || mode == 9u || mode == 10u || mode == 11u;
}

static bool t1_fast(uint8_t mode)
{
    return mode == 5u || mode == 6u || mode == 7u || mode == 14u || mode == 15u;
}

static void t1_step(avr_t *a)
{
    avr_timer1_t  *t    = &a->timer1;
    const uint8_t  mode = t1_mode(a);
    const uint16_t top  = t1_top(a, mode);

    if (t1_phase_correct(mode)) {
        if (t->counting_up) {
            if (t->tcnt >= top) {
                t->counting_up = false;
                t->ocra = t->ocra_buf;
                t->ocrb = t->ocrb_buf;
                if (t->tcnt > 0u) { t->tcnt--; }
            } else {
                t->tcnt++;
            }
        } else if (t->tcnt == 0u) {
            t->counting_up = true;
            avr_irq_raise(a, AVR_IRQ_TIMER1_OVF);
            if (top > 0u) { t->tcnt++; }
        } else {
            t->tcnt--;
        }
    } else if (t->tcnt >= top) {
        t->tcnt = 0u;
        if (t1_fast(mode)) {
            avr_irq_raise(a, AVR_IRQ_TIMER1_OVF);
            t->ocra = t->ocra_buf;
            t->ocrb = t->ocrb_buf;
        } else if (top == 0xFFFFu) {
            avr_irq_raise(a, AVR_IRQ_TIMER1_OVF);
        }
    } else {
        t->tcnt++;
    }

    if (t->tcnt == t->ocra) { avr_irq_raise(a, AVR_IRQ_TIMER1_COMPA); }
    if (t->tcnt == t->ocrb) { avr_irq_raise(a, AVR_IRQ_TIMER1_COMPB); }
}

/* ------------------------------------------------------------------ tick */

void avr_timer_reset(avr_t *a)
{
    avr_timer0_t *t0 = &a->timer0;
    avr_timer1_t *t1 = &a->timer1;

    t0->tcnt = 0u; t0->ocra = 0u; t0->ocrb = 0u;
    t0->ocra_buf = 0u; t0->ocrb_buf = 0u;
    t0->tccra = 0u; t0->tccrb = 0u; t0->counting_up = true;

    t1->tcnt = 0u; t1->ocra = 0u; t1->ocrb = 0u; t1->icr = 0u;
    t1->ocra_buf = 0u; t1->ocrb_buf = 0u;
    t1->tccra = 0u; t1->tccrb = 0u; t1->tccrc = 0u;
    t1->temp = 0u; t1->counting_up = true;
}

void avr_timer_tick(avr_t *a, uint8_t cycles)
{
    for (uint8_t i = 0u; i < cycles; i++) {
        a->prescaler++;
        if (prescaler_tick(a, a->timer0.tccrb)) { t0_step(a); }
        if (prescaler_tick(a, a->timer1.tccrb)) { t1_step(a); }
    }
}

void avr_timer1_capture(avr_t *a)
{
    if (a == NULL) {
        return;
    }
    a->timer1.icr = a->timer1.tcnt; /* 7810D 16.6 */
    avr_irq_raise(a, AVR_IRQ_TIMER1_CAPT);
}

/* -------------------------------------------------------------- I/O ports */

/* The low byte is what actually commits the access (16.3). Reading it latches
 * the high byte into TEMP; writing the high byte just parks it there. */
static uint8_t read16_low(avr_timer1_t *t, uint16_t value)
{
    t->temp = (uint8_t)(value >> 8);
    return (uint8_t)(value & 0xFFu);
}

static uint16_t write16_low(avr_timer1_t *t, uint8_t value)
{
    return (uint16_t)(((uint16_t)t->temp << 8) | value);
}

bool avr_timer_io_read(avr_t *a, uint16_t addr, uint8_t *out)
{
    avr_timer1_t *t1 = &a->timer1;

    switch (addr) {
    case AVR_REG_TCCR0A: *out = a->timer0.tccra; return true;
    case AVR_REG_TCCR0B: *out = a->timer0.tccrb; return true;
    case AVR_REG_TCNT0:  *out = a->timer0.tcnt;  return true;
    case AVR_REG_OCR0A:  *out = a->timer0.ocra;  return true;
    case AVR_REG_OCR0B:  *out = a->timer0.ocrb;  return true;

    case AVR_REG_TCCR1A: *out = t1->tccra; return true;
    case AVR_REG_TCCR1B: *out = t1->tccrb; return true;
    case AVR_REG_TCCR1C: *out = t1->tccrc; return true;

    case AVR_REG_TCNT1L: *out = read16_low(t1, t1->tcnt); return true;
    case AVR_REG_ICR1L:  *out = read16_low(t1, t1->icr);  return true;
    case AVR_REG_OCR1AL: *out = read16_low(t1, t1->ocra); return true;
    case AVR_REG_OCR1BL: *out = read16_low(t1, t1->ocrb); return true;

    case AVR_REG_TCNT1H:
    case AVR_REG_ICR1H:
    case AVR_REG_OCR1AH:
    case AVR_REG_OCR1BH:
        *out = t1->temp;
        return true;

    default:
        return false;
    }
}

bool avr_timer_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    avr_timer0_t *t0 = &a->timer0;
    avr_timer1_t *t1 = &a->timer1;

    switch (addr) {
    case AVR_REG_TCCR0A:
        t0->tccra = value;
        return true;
    case AVR_REG_TCCR0B:
        t0->tccrb = value;
        return true;
    case AVR_REG_TCNT0:
        t0->tcnt = value;
        return true;
    case AVR_REG_OCR0A:
        // In a PWM mode this is buffered until TOP or BOTTOM (15.7.3).
        t0->ocra_buf = value;
        if (t0_mode(a) == 0u || t0_mode(a) == 2u) { t0->ocra = value; }
        return true;
    case AVR_REG_OCR0B:
        t0->ocrb_buf = value;
        if (t0_mode(a) == 0u || t0_mode(a) == 2u) { t0->ocrb = value; }
        return true;

    case AVR_REG_TCCR1A:
        t1->tccra = value;
        return true;
    case AVR_REG_TCCR1B:
        t1->tccrb = value;
        return true;
    case AVR_REG_TCCR1C:
        t1->tccrc = value;
        return true;

    case AVR_REG_TCNT1H:
    case AVR_REG_ICR1H:
    case AVR_REG_OCR1AH:
    case AVR_REG_OCR1BH:
        t1->temp = value;
        return true;

    case AVR_REG_TCNT1L:
        t1->tcnt = write16_low(t1, value);
        return true;
    case AVR_REG_ICR1L:
        t1->icr = write16_low(t1, value);
        return true;
    case AVR_REG_OCR1AL: {
        const uint16_t v = write16_low(t1, value);
        const uint8_t  m = t1_mode(a);
        t1->ocra_buf = v;
        if (m == 0u || m == 4u || m == 12u) { t1->ocra = v; }
        return true;
    }
    case AVR_REG_OCR1BL: {
        const uint16_t v = write16_low(t1, value);
        const uint8_t  m = t1_mode(a);
        t1->ocrb_buf = v;
        if (m == 0u || m == 4u || m == 12u) { t1->ocrb = v; }
        return true;
    }

    case AVR_REG_GTCCR:
        // PSRSYNC resets the prescaler both timers share (17.4.1).
        if ((value & 0x01u) != 0u) {
            a->prescaler = 0u;
        }
        avr_io_poke(a, addr, (uint8_t)(value & 0x80u));
        return true;

    default:
        return false;
    }
}

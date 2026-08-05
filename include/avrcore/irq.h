/*
 * Interrupts (11).
 *
 * There's no priority register on this chip. Priority is just the vector
 * address, lowest wins, and the vectors sit two words apart because each one
 * holds a 32-bit JMP.
 *
 * There's also no "pending interrupts" bitmap here. An interrupt is pending
 * exactly when its flag bit and its enable bit are both set, and both of
 * those are ordinary I/O registers firmware can scribble on. Recomputing that
 * every step costs 25 bit tests and saves a whole category of bug: firmware
 * that clears a flag by hand, or masks an interrupt while it's pending, just
 * works, without the emulator having to remember to mirror the change.
 *
 * Two things clear a flag (11.7). Hardware does it on vector entry for most
 * sources, and firmware does it by writing a ONE to the bit. That second one
 * catches people out constantly since it's backwards from every other
 * register: TIFR0 |= (1 << TOV0) clears TOV0, and &= ~(1 << TOV0) does
 * nothing at all.
 *
 * A few sources don't clear on entry, because their flag means "this is still
 * true" rather than "this happened": USART RXC (cleared by reading UDR0),
 * UDRE (by writing UDR0), TWI TWINT, and EE/SPM ready, which are pure level
 * signals. A handler that doesn't fix the underlying condition re-enters
 * forever, which is exactly how real firmware hangs.
 */
#ifndef AVRCORE_IRQ_H
#define AVRCORE_IRQ_H

#include "avrcore/avr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Table 11-6, in priority order. Value is the datasheet's vector number minus
 * one; the word address is value * 2. */
typedef enum {
    AVR_IRQ_RESET = 0,
    AVR_IRQ_INT0,
    AVR_IRQ_INT1,
    AVR_IRQ_PCINT0,
    AVR_IRQ_PCINT1,
    AVR_IRQ_PCINT2,
    AVR_IRQ_WDT,
    AVR_IRQ_TIMER2_COMPA,
    AVR_IRQ_TIMER2_COMPB,
    AVR_IRQ_TIMER2_OVF,
    AVR_IRQ_TIMER1_CAPT,
    AVR_IRQ_TIMER1_COMPA,
    AVR_IRQ_TIMER1_COMPB,
    AVR_IRQ_TIMER1_OVF,
    AVR_IRQ_TIMER0_COMPA,
    AVR_IRQ_TIMER0_COMPB,
    AVR_IRQ_TIMER0_OVF,
    AVR_IRQ_SPI_STC,
    AVR_IRQ_USART_RX,
    AVR_IRQ_USART_UDRE,
    AVR_IRQ_USART_TX,
    AVR_IRQ_ADC,
    AVR_IRQ_EE_READY,
    AVR_IRQ_ANALOG_COMP,
    AVR_IRQ_TWI,
    AVR_IRQ_SPM_READY,
    AVR_IRQ_COUNT
} avr_irq_t;

/* Assumes IVSEL is clear, so vectors are at the bottom of flash (11.5). */
#define AVR_IRQ_VECTOR_WORD(irq) ((uint16_t)((unsigned int)(irq) * 2u))

/* Highest-priority interrupt that's flagged and enabled, or AVR_IRQ_COUNT if
 * there isn't one. Ignores the global I bit and changes nothing. */
avr_irq_t avr_irq_pending(const avr_t *avr);

/* Set a flag the way the peripheral would. A host can call this too, to poke
 * in an external event like an INT0 edge. The level-driven sources with no
 * flag bit ignore it. */
void avr_irq_raise(avr_t *avr, avr_irq_t irq);
void avr_irq_clear(avr_t *avr, avr_irq_t irq);
bool avr_irq_is_flagged(const avr_t *avr, avr_irq_t irq);

/* Clear the flag if this source clears on entry, push the PC, drop I, jump to
 * the vector. Always 4 cycles (11.7.1). The JMP or RJMP sitting at the vector
 * costs its own on top, which is where the familiar 7-cycle latency comes
 * from. */
uint8_t avr_irq_enter(avr_t *avr, avr_irq_t irq);

/*
 * How a store to `addr` should be applied. Returns true if this address holds
 * interrupt flags, and fills in which bits a written ONE clears and which
 * bits a normal store can change. Anything in neither mask is reserved and
 * must be left alone. Returns false with sensible defaults otherwise, so the
 * caller doesn't have to branch.
 */
bool avr_irq_flag_masks(uint16_t addr, uint8_t *w1c, uint8_t *writable);

#ifdef __cplusplus
}
#endif

#endif

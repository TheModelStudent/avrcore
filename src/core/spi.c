#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "internal.h"

/*
 * SPI, master mode only (19). Writing SPDR with SPE and MSTR set shifts a byte
 * out over 8 SCK periods; at the end the byte that came back on MISO is in
 * SPDR and SPIF goes up. What sits on the other end of the wire is the host's
 * business: it gets one callback per byte, with the byte that went out, and
 * returns the one that came back. With nothing attached MISO floats high.
 *
 * Not modelled: slave mode, the SS pin pulling a master back into slave mode,
 * and the pins themselves (DDRB doesn't matter, and nothing toggles on
 * PB3-PB5). DORD, CPOL and CPHA are stored but change nothing, since there is
 * no wire to get them wrong on.
 */

/* SCK is f_cpu / divider, by SPR1:0 (Table 19-5), halved by SPI2X. */
static uint32_t byte_cycles(const avr_t *a)
{
    static const uint32_t divider[4] = { 4u, 16u, 64u, 128u };
    uint32_t div = divider[avr_io_peek(a, AVR_REG_SPCR) & 0x03u];

    if (avr_io_bit(a, AVR_REG_SPSR, AVR_SPSR_SPI2X)) {
        div /= 2u;
    }
    return 8u * div;
}

/* SPIF and WCOL clear when SPSR has been read with SPIF set and SPDR is
 * accessed after that (19.5.2). Either order of read or write on SPDR will do. */
static void finish_clear_sequence(avr_t *a)
{
    if (a->spi.spif_seen && avr_io_bit(a, AVR_REG_SPSR, AVR_SPSR_SPIF)) {
        avr_io_poke(a, AVR_REG_SPSR,
                    (uint8_t)(avr_io_peek(a, AVR_REG_SPSR) &
                              (uint8_t)~((1u << AVR_SPSR_SPIF) | (1u << AVR_SPSR_WCOL))));
    }
    a->spi.spif_seen = false;
}

void avr_spi_reset(avr_t *a)
{
    a->spi.busy      = false;
    a->spi.countdown = 0u;
    a->spi.tx        = 0u;
    a->spi.spif_seen = false;
}

void avr_spi_tick(avr_t *a, uint8_t cycles)
{
    avr_spi_t *s = &a->spi;
    uint8_t    miso;

    if (!s->busy) {
        return;
    }
    // Switching the SPI off mid-byte abandons the byte.
    if (!avr_io_bit(a, AVR_REG_SPCR, AVR_SPCR_SPE)) {
        s->busy = false;
        return;
    }
    if (s->countdown > cycles) {
        s->countdown -= cycles;
        return;
    }

    s->countdown = 0u;
    s->busy      = false;
    miso = (a->spi_xfer != NULL) ? a->spi_xfer(a->spi_xfer_ctx, s->tx) : 0xFFu;
    avr_io_poke(a, AVR_REG_SPDR, miso);
    s->spif_seen = false; /* a fresh SPIF needs a fresh SPSR read */
    avr_irq_raise(a, AVR_IRQ_SPI_STC); /* sets SPIF; taken if SPIE is on */
}

bool avr_spi_io_read(avr_t *a, uint16_t addr, uint8_t *out)
{
    if (addr == AVR_REG_SPSR) {
        *out = avr_io_peek(a, AVR_REG_SPSR);
        if (avr_bit(*out, AVR_SPSR_SPIF)) {
            a->spi.spif_seen = true;
        }
        return true;
    }
    if (addr == AVR_REG_SPDR) {
        finish_clear_sequence(a);
        *out = avr_io_peek(a, AVR_REG_SPDR); /* the receive buffer */
        return true;
    }
    return false;
}

bool avr_spi_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    avr_spi_t *s = &a->spi;

    if (addr == AVR_REG_SPSR) {
        // Only SPI2X is writable; SPIF and WCOL are read-only, the rest reserved.
        avr_io_poke(a, AVR_REG_SPSR,
                    (uint8_t)((avr_io_peek(a, AVR_REG_SPSR) & 0xC0u) |
                              (value & (1u << AVR_SPSR_SPI2X))));
        return true;
    }
    if (addr != AVR_REG_SPDR) {
        return false;
    }

    finish_clear_sequence(a);
    if (s->busy) {
        // 19.5.2: a write during a transfer sets WCOL and is otherwise lost.
        avr_io_set_bit(a, AVR_REG_SPSR, AVR_SPSR_WCOL, true);
        return true;
    }
    if (avr_io_bit(a, AVR_REG_SPCR, AVR_SPCR_SPE) && avr_io_bit(a, AVR_REG_SPCR, AVR_SPCR_MSTR)) {
        s->tx        = value;
        s->busy      = true;
        s->countdown = byte_cycles(a);
    }
    return true;
}

void avr_spi_on_transfer(avr_t *a, avr_spi_xfer_fn fn, void *ctx)
{
    if (a == NULL) {
        return;
    }
    a->spi_xfer     = fn;
    a->spi_xfer_ctx = ctx;
}

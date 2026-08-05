#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "internal.h"

static uint16_t ubrr(const avr_t *a)
{
    return (uint16_t)((((uint16_t)avr_io_peek(a, AVR_REG_UBRR0H) & 0x0Fu) << 8) |
                      avr_io_peek(a, AVR_REG_UBRR0L));
}

// UCSZ is split across two registers: bit 2 in UCSR0B, bits 1:0 in UCSR0C.
static uint8_t data_bits(const avr_t *a)
{
    const uint8_t ucsz = (uint8_t)((avr_io_bit(a, AVR_REG_UCSR0B, AVR_UCSR0B_UCSZ02) ? 4u : 0u) |
                                   ((avr_io_peek(a, AVR_REG_UCSR0C) >> 1) & 0x03u));
    return (ucsz == 7u) ? 9u : (uint8_t)(5u + ucsz);
}

uint8_t avr_usart_frame_bits(const avr_t *a)
{
    uint8_t bits;

    if (a == NULL) {
        return 0u;
    }
    bits = (uint8_t)(1u + data_bits(a));
    if ((avr_io_peek(a, AVR_REG_UCSR0C) & 0x20u) != 0u) { bits++; }  /* UPM01 */
    if ((avr_io_peek(a, AVR_REG_UCSR0C) & 0x08u) != 0u) { bits++; }  /* USBS0 */
    return (uint8_t)(bits + 1u);
}

// 16 cycles a bit normally, 8 with U2X0 set (Table 20-1).
uint32_t avr_usart_frame_cycles(const avr_t *a)
{
    uint32_t per_bit;

    if (a == NULL) {
        return 0u;
    }
    per_bit = avr_io_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_U2X0) ? 8u : 16u;
    return per_bit * ((uint32_t)ubrr(a) + 1u) * avr_usart_frame_bits(a);
}

void avr_usart_reset(avr_t *a)
{
    avr_usart_t *u = &a->usart0;

    u->rx_count       = 0u;
    u->tx_buffer      = 0u;
    u->tx_buffer_full = false;
    u->tx_shifting    = false;
    u->tx_countdown   = 0u;
    u->tx_shift_byte  = 0u;
    u->rx_shifting    = false;
    u->rx_countdown   = 0u;
    u->rx_shift_byte  = 0u;

    // UDRE0 comes up set, because the buffer starts empty.
    avr_io_poke(a, AVR_REG_UCSR0A, (uint8_t)(1u << AVR_UCSR0A_UDRE0));
    avr_io_poke(a, AVR_REG_UCSR0C, 0x06u); /* 8N1 */
}

static void rx_complete(avr_t *a)
{
    avr_usart_t *u = &a->usart0;

    if (u->rx_count >= 2u) {
        avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_DOR0, true); /* 20.7.3 */
        return;
    }
    u->rx_fifo[u->rx_count] = u->rx_shift_byte;
    u->rx_count++;
    avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_RXC0, true);
}

void avr_usart_tick(avr_t *a, uint8_t cycles)
{
    avr_usart_t *u = &a->usart0;
    uint32_t     frame;

    if (u->tx_shifting) {
        if (u->tx_countdown > cycles) {
            u->tx_countdown -= cycles;
        } else {
            u->tx_countdown = 0u;
            u->tx_shifting  = false;
            if (a->usart_tx != NULL) {
                a->usart_tx(a->usart_tx_ctx, u->tx_shift_byte);
            }
            avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_TXC0, true);
        }
    }

    if (!u->tx_shifting && u->tx_buffer_full &&
        avr_io_bit(a, AVR_REG_UCSR0B, AVR_UCSR0B_TXEN0)) {
        u->tx_shift_byte   = u->tx_buffer;
        u->tx_buffer_full  = false;
        frame              = avr_usart_frame_cycles(a);
        u->tx_countdown    = (frame == 0u) ? 1u : frame;
        u->tx_shifting     = true;
        avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_UDRE0, true);
    }

    if (u->rx_shifting) {
        if (u->rx_countdown > cycles) {
            u->rx_countdown -= cycles;
        } else {
            u->rx_countdown = 0u;
            u->rx_shifting  = false;
            rx_complete(a);
        }
    }
}

bool avr_usart_receive(avr_t *a, uint8_t byte)
{
    avr_usart_t *u;
    uint32_t     frame;

    if (a == NULL) {
        return false;
    }
    u = &a->usart0;
    if (u->rx_shifting || !avr_io_bit(a, AVR_REG_UCSR0B, AVR_UCSR0B_RXEN0)) {
        return false;
    }

    frame           = avr_usart_frame_cycles(a);
    u->rx_shift_byte = byte;
    u->rx_countdown  = (frame == 0u) ? 1u : frame;
    u->rx_shifting   = true;
    return true;
}

void avr_usart_on_tx(avr_t *a, avr_usart_tx_fn fn, void *ctx)
{
    if (a == NULL) {
        return;
    }
    a->usart_tx     = fn;
    a->usart_tx_ctx = ctx;
}

bool avr_usart_io_read(avr_t *a, uint16_t addr, uint8_t *out)
{
    avr_usart_t *u = &a->usart0;

    if (addr != AVR_REG_UDR0) {
        return false;
    }

    // Reading UDR0 pops the FIFO, and RXC0 drops once it's empty (20.11.1).
    if (u->rx_count == 0u) {
        *out = 0u;
        return true;
    }

    *out = u->rx_fifo[0];
    u->rx_fifo[0] = u->rx_fifo[1];
    u->rx_count--;
    if (u->rx_count == 0u) {
        avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_RXC0, false);
    }
    return true;
}

bool avr_usart_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    avr_usart_t *u = &a->usart0;

    if (addr != AVR_REG_UDR0) {
        return false;
    }
    if (!avr_io_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_UDRE0)) {
        return true; /* buffer full; the write is lost, as on hardware */
    }

    u->tx_buffer      = value;
    u->tx_buffer_full = true;
    avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_UDRE0, false);
    avr_io_set_bit(a, AVR_REG_UCSR0A, AVR_UCSR0A_TXC0, false);
    return true;
}

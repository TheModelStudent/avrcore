#include "avrcore/atmega328p.h"
#include "avrcore/peripherals.h"
#include "internal.h"

typedef struct {
    uint16_t      pin_addr;
    uint16_t      ddr_addr;
    uint16_t      port_addr;
    avr_port_id_t id;
} port_map_t;

/* 7810D 14.4 */
static const port_map_t port_map[AVR_PORT_COUNT] = {
    { AVR_REG_PINB, AVR_REG_DDRB, AVR_REG_PORTB, AVR_PORT_B },
    { AVR_REG_PINC, AVR_REG_DDRC, AVR_REG_PORTC, AVR_PORT_C },
    { AVR_REG_PIND, AVR_REG_DDRD, AVR_REG_PORTD, AVR_PORT_D }
};

static const port_map_t *find_port(uint16_t addr)
{
    for (unsigned int i = 0u; i < (unsigned int)AVR_PORT_COUNT; i++) {
        if (addr == port_map[i].pin_addr || addr == port_map[i].ddr_addr ||
            addr == port_map[i].port_addr) {
            return &port_map[i];
        }
    }
    return NULL;
}

/* An output pin reads back its own latch. An input pin reads whatever is
 * driving it, or falls back to the pull-up when nothing is (14.2.1). */
static uint8_t pin_levels(const avr_port_t *p)
{
    const uint8_t as_output = (uint8_t)(p->port & p->ddr);
    const uint8_t as_driven = (uint8_t)(p->drive & p->drive_mask & (uint8_t)~p->ddr);
    const uint8_t as_pulled = (uint8_t)(p->port & (uint8_t)~p->drive_mask & (uint8_t)~p->ddr);
    return (uint8_t)(as_output | as_driven | as_pulled);
}

static void notify(avr_t *a, const port_map_t *m)
{
    if (a->port_write != NULL) {
        a->port_write(a->port_write_ctx, m->id, a->port[m->id].port, a->port[m->id].ddr);
    }
}

void avr_gpio_reset(avr_t *a)
{
    for (unsigned int i = 0u; i < (unsigned int)AVR_PORT_COUNT; i++) {
        a->port[i].port = 0u;
        a->port[i].ddr  = 0u;
        // drive/drive_mask are the host's, not the chip's, so a reset leaves
        // whatever the test bench has wired up alone.
    }
}

bool avr_gpio_io_read(avr_t *a, uint16_t addr, uint8_t *out)
{
    const port_map_t *m = find_port(addr);

    if (m == NULL) {
        return false;
    }
    if (addr == m->pin_addr) {
        *out = pin_levels(&a->port[m->id]);
    } else if (addr == m->ddr_addr) {
        *out = a->port[m->id].ddr;
    } else {
        *out = a->port[m->id].port;
    }
    return true;
}

bool avr_gpio_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    const port_map_t *m = find_port(addr);

    if (m == NULL) {
        return false;
    }

    if (addr == m->pin_addr) {
        // Writing a one to PINxn toggles PORTxn (14.2.2). Easy to miss.
        a->port[m->id].port ^= value;
    } else if (addr == m->ddr_addr) {
        a->port[m->id].ddr = value;
    } else {
        a->port[m->id].port = value;
    }
    notify(a, m);
    return true;
}

void avr_gpio_drive_pin(avr_t *a, avr_port_id_t port, uint8_t pin, bool level, bool driven)
{
    uint8_t mask;

    if (a == NULL || (unsigned int)port >= (unsigned int)AVR_PORT_COUNT || pin > 7u) {
        return;
    }
    mask = (uint8_t)(1u << pin);

    if (driven) {
        a->port[port].drive_mask |= mask;
        if (level) {
            a->port[port].drive |= mask;
        } else {
            a->port[port].drive = (uint8_t)(a->port[port].drive & (uint8_t)~mask);
        }
    } else {
        a->port[port].drive_mask = (uint8_t)(a->port[port].drive_mask & (uint8_t)~mask);
        a->port[port].drive      = (uint8_t)(a->port[port].drive & (uint8_t)~mask);
    }
}

bool avr_gpio_read_pin(const avr_t *a, avr_port_id_t port, uint8_t pin)
{
    if (a == NULL || (unsigned int)port >= (unsigned int)AVR_PORT_COUNT || pin > 7u) {
        return false;
    }
    return avr_bit(pin_levels(&a->port[port]), pin);
}

void avr_gpio_on_write(avr_t *a, avr_port_write_fn fn, void *ctx)
{
    if (a == NULL) {
        return;
    }
    a->port_write     = fn;
    a->port_write_ctx = ctx;
}

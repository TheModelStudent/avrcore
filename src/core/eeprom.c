#include "avrcore/atmega328p.h"
#include "avrcore/peripherals.h"
#include "internal.h"

// An erase-and-write is self-timed and takes 3.4 ms (Table 8-1).
#define EEPROM_WRITE_US 3400u

static uint16_t eeprom_addr(const avr_t *a)
{
    return (uint16_t)(((((uint16_t)avr_io_peek(a, AVR_REG_EEARH)) & 0x03u) << 8) |
                      avr_io_peek(a, AVR_REG_EEARL));
}

void avr_eeprom_reset(avr_t *a)
{
    a->eeprom_ctl.write_countdown = 0u;
    a->eeprom_ctl.eempe_countdown = 0u;
}

void avr_eeprom_tick(avr_t *a, uint8_t cycles)
{
    avr_eeprom_t *e = &a->eeprom_ctl;

    // Hardware drops EEMPE four cycles after it's set (8.6.3).
    if (e->eempe_countdown > 0u) {
        if (e->eempe_countdown > cycles) {
            e->eempe_countdown = (uint8_t)(e->eempe_countdown - cycles);
        } else {
            e->eempe_countdown = 0u;
            avr_io_set_bit(a, AVR_REG_EECR, AVR_EECR_EEMPE, false);
        }
    }

    if (e->write_countdown > 0u) {
        if (e->write_countdown > cycles) {
            e->write_countdown -= cycles;
        } else {
            e->write_countdown = 0u;
            /* Clearing EEPE is what makes EE READY pending, so there is no
             * flag to raise here. */
            avr_io_set_bit(a, AVR_REG_EECR, AVR_EECR_EEPE, false);
        }
    }
}

/* There is no read hook: EECR, EEDR and EEAR all read back from the ordinary
 * I/O backing store, so there is nothing to intercept. */
bool avr_eeprom_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    avr_eeprom_t *e = &a->eeprom_ctl;
    uint8_t       old;
    uint16_t      target;

    if (addr != AVR_REG_EECR) {
        return false;
    }

    old = avr_io_peek(a, AVR_REG_EECR);

    /* EEPE and EEMPE are the only bits with behaviour; EERE self-clears. */
    avr_io_poke(a, AVR_REG_EECR, (uint8_t)(value & 0x3Cu));

    if ((value & (1u << AVR_EECR_EEMPE)) != 0u) {
        avr_io_set_bit(a, AVR_REG_EECR, AVR_EECR_EEMPE, true);
        e->eempe_countdown = 4u;
    }

    target = eeprom_addr(a);

    /* A write only starts if EEMPE was already up, and only within four
     * cycles of it going up. That's the whole point of the handshake. */
    if ((value & (1u << AVR_EECR_EEPE)) != 0u &&
        (old & (1u << AVR_EECR_EEMPE)) != 0u && e->write_countdown == 0u) {
        if (target < AVR_EEPROM_BYTES) {
            a->eeprom[target] = avr_io_peek(a, AVR_REG_EEDR);
        }
        avr_io_set_bit(a, AVR_REG_EECR, AVR_EECR_EEPE, true);
        avr_io_set_bit(a, AVR_REG_EECR, AVR_EECR_EEMPE, false);
        e->eempe_countdown = 0u;
        e->write_countdown = (a->f_cpu / 1000000u) * EEPROM_WRITE_US;
        if (e->write_countdown == 0u) {
            e->write_countdown = 1u;
        }
    }

    if ((value & (1u << AVR_EECR_EERE)) != 0u && e->write_countdown == 0u) {
        avr_io_poke(a, AVR_REG_EEDR, (target < AVR_EEPROM_BYTES) ? a->eeprom[target] : 0xFFu);
        a->stall_cycles = 4u; /* 8.6.3 */
    }

    return true;
}

avr_result_t avr_eeprom_read(const avr_t *a, uint16_t addr, uint8_t *out)
{
    if (a == NULL || out == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    if (addr >= AVR_EEPROM_BYTES) {
        return AVR_ERR_BAD_ADDRESS;
    }
    *out = a->eeprom[addr];
    return AVR_OK;
}

avr_result_t avr_eeprom_write(avr_t *a, uint16_t addr, uint8_t value)
{
    if (a == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    if (addr >= AVR_EEPROM_BYTES) {
        return AVR_ERR_BAD_ADDRESS;
    }
    a->eeprom[addr] = value;
    return AVR_OK;
}

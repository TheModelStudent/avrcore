#include "avrcore/atmega328p.h"
#include "avrcore/avr.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"

static uint8_t *io_slot(avr_t *a, uint16_t addr)
{
    return &a->io[addr - AVR_IO_BASE];
}

uint8_t avr_mem_read8(avr_t *a, uint16_t addr)
{
    if (addr < AVR_NUM_REGS) {
        return a->r[addr];
    }

    if (addr < AVR_SRAM_BASE) {
        uint8_t value;

        switch (addr) {
        case AVR_REG_SREG: return a->sreg;
        case AVR_REG_SPL:  return (uint8_t)(a->sp & 0xFFu);
        case AVR_REG_SPH:  return (uint8_t)(a->sp >> 8);
        default:           break;
        }

        if (avr_peripherals_io_read(a, addr, &value)) {
            return value;
        }
        return *io_slot(a, addr);
    }

    if (addr <= AVR_RAMEND) {
        return a->sram[addr - AVR_SRAM_BASE];
    }

    a->warnings.oob_reads++;
    return 0xFFu;
}

void avr_mem_write8(avr_t *a, uint16_t addr, uint8_t value)
{
    if (addr < AVR_NUM_REGS) {
        a->r[addr] = value;
        return;
    }

    if (addr < AVR_SRAM_BASE) {
        uint8_t w1c, writable, old;

        switch (addr) {
        case AVR_REG_SREG:
            a->sreg = value;
            return;
        case AVR_REG_SPL:
            a->sp = (uint16_t)((a->sp & 0xFF00u) | value);
            return;
        case AVR_REG_SPH:
            a->sp = (uint16_t)((a->sp & 0x00FFu) | ((unsigned int)value << 8));
            return;
        default:
            break;
        }

        if (avr_peripherals_io_write(a, addr, value)) {
            return;
        }

        /* Flag registers are backwards: a written one clears the bit and a
         * written zero does nothing (11.7). Everything else is a plain store. */
        if (avr_irq_flag_masks(addr, &w1c, &writable)) {
            old  = *io_slot(a, addr);
            old  = (uint8_t)(old & (uint8_t)~(value & w1c));
            old  = (uint8_t)((old & (uint8_t)~writable) | (value & writable));
            *io_slot(a, addr) = old;
            return;
        }

        *io_slot(a, addr) = value;
        return;
    }

    if (addr <= AVR_RAMEND) {
        a->sram[addr - AVR_SRAM_BASE] = value;
        return;
    }

    a->warnings.oob_writes++;
}

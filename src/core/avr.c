#include <string.h>

#include "avrcore/atmega328p.h"
#include "avrcore/avr.h"
#include "avrcore/peripherals.h"

#define AVR_DEFAULT_F_CPU 16000000u

const char *avr_result_str(avr_result_t result)
{
    switch (result) {
    case AVR_OK:                   return "ok";
    case AVR_ERR_NULL_ARG:         return "null argument";
    case AVR_ERR_BAD_REGISTER:     return "register index out of range";
    case AVR_ERR_BAD_ADDRESS:      return "address out of range";
    case AVR_ERR_BAD_SIZE:         return "bad size or alignment";
    case AVR_ERR_ILLEGAL_OPCODE:   return "illegal opcode";
    case AVR_ERR_HALTED:           return "core halted";
    default:                       return "unknown result";
    }
}

avr_result_t avr_init(avr_t *a)
{
    if (a == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    memset(a, 0, sizeof(*a));
    memset(a->eeprom, 0xFF, sizeof(a->eeprom));
    a->f_cpu = AVR_DEFAULT_F_CPU;
    return avr_reset(a);
}

avr_result_t avr_reset(avr_t *a)
{
    if (a == NULL) {
        return AVR_ERR_NULL_ARG;
    }

    memset(a->r, 0, sizeof(a->r));
    memset(a->io, 0, sizeof(a->io));

    a->sreg = 0u;
    a->sp   = AVR_RAMEND; /* 7810D 7.5.1: SP resets to RAMEND */
    a->pc   = 0u;

    a->cycles       = 0u;
    a->stall_cycles = 0u;
    a->halted       = false;
    a->sleeping     = false;
    a->break_hit    = false;
    a->irq_inhibit  = false;

    memset(&a->warnings, 0, sizeof(a->warnings));

    if (a->f_cpu == 0u) {
        a->f_cpu = AVR_DEFAULT_F_CPU;
    }

    avr_peripherals_reset(a);
    return AVR_OK;
}

avr_result_t avr_load_flash(avr_t *a, uint32_t byte_addr, const uint8_t *data, size_t len_bytes)
{
    if (a == NULL || (data == NULL && len_bytes > 0u)) {
        return AVR_ERR_NULL_ARG;
    }
    if ((byte_addr & 1u) != 0u || (len_bytes & 1u) != 0u) {
        return AVR_ERR_BAD_SIZE;
    }
    if (byte_addr > AVR_FLASH_BYTES || len_bytes > (size_t)(AVR_FLASH_BYTES - byte_addr)) {
        return AVR_ERR_BAD_SIZE;
    }

    for (size_t i = 0u; i < len_bytes; i += 2u) {
        const uint16_t word = (uint16_t)((uint16_t)data[i] | ((uint16_t)data[i + 1u] << 8));
        a->flash[(byte_addr + i) / 2u] = word;
    }
    return AVR_OK;
}

avr_result_t avr_read_reg(const avr_t *a, uint8_t reg, uint8_t *out)
{
    if (a == NULL || out == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    if (reg >= AVR_NUM_REGS) {
        return AVR_ERR_BAD_REGISTER;
    }
    *out = a->r[reg];
    return AVR_OK;
}

avr_result_t avr_write_reg(avr_t *a, uint8_t reg, uint8_t value)
{
    if (a == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    if (reg >= AVR_NUM_REGS) {
        return AVR_ERR_BAD_REGISTER;
    }
    a->r[reg] = value;
    return AVR_OK;
}


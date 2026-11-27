#include "avrcore/peripherals.h"

#include "avrcore/atmega328p.h"
#include "internal.h"

uint8_t avr_io_peek(const avr_t *a, uint16_t addr)
{
    return a->io[addr - AVR_IO_BASE];
}

void avr_io_poke(avr_t *a, uint16_t addr, uint8_t value)
{
    a->io[addr - AVR_IO_BASE] = value;
}

bool avr_io_bit(const avr_t *a, uint16_t addr, uint8_t bit)
{
    return avr_bit(avr_io_peek(a, addr), bit);
}

void avr_io_set_bit(avr_t *a, uint16_t addr, uint8_t bit, bool value)
{
    const uint8_t mask = (uint8_t)(1u << bit);
    const uint8_t old  = avr_io_peek(a, addr);
    avr_io_poke(a, addr, value ? (uint8_t)(old | mask) : (uint8_t)(old & (uint8_t)~mask));
}

void avr_peripherals_reset(avr_t *a)
{
    a->prescaler = 0u;
    avr_gpio_reset(a);
    avr_timer_reset(a);
    avr_usart_reset(a);
    avr_eeprom_reset(a);
    avr_spi_reset(a);
    avr_adc_reset(a);
}

void avr_peripherals_tick(avr_t *a, uint8_t cycles)
{
    avr_timer_tick(a, cycles);
    avr_usart_tick(a, cycles);
    avr_eeprom_tick(a, cycles);
    avr_spi_tick(a, cycles);
    avr_adc_tick(a, cycles);
}

bool avr_peripherals_io_read(avr_t *a, uint16_t addr, uint8_t *out)
{
    return avr_gpio_io_read(a, addr, out) ||
           avr_timer_io_read(a, addr, out) ||
           avr_usart_io_read(a, addr, out) ||
           avr_spi_io_read(a, addr, out) ||
           avr_adc_io_read(a, addr, out);
}

bool avr_peripherals_io_write(avr_t *a, uint16_t addr, uint8_t value)
{
    return avr_gpio_io_write(a, addr, value) ||
           avr_timer_io_write(a, addr, value) ||
           avr_usart_io_write(a, addr, value) ||
           avr_eeprom_io_write(a, addr, value) ||
           avr_spi_io_write(a, addr, value) ||
           avr_adc_io_write(a, addr, value);
}

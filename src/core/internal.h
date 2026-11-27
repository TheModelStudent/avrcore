/* Shared between the peripheral translation units. Not installed. */
#ifndef AVRCORE_INTERNAL_H
#define AVRCORE_INTERNAL_H

#include "avrcore/avr.h"

/* uint8_t promotes to signed int before a shift, which makes the following
 * & 1u a sign conversion. Every bit test in the core goes through here so
 * that cast lives in one place. */
static inline bool avr_bit(uint8_t value, uint8_t bit)
{
    return (((unsigned int)value >> bit) & 1u) != 0u;
}

uint8_t avr_io_peek(const avr_t *a, uint16_t addr);
void    avr_io_poke(avr_t *a, uint16_t addr, uint8_t value);
bool    avr_io_bit(const avr_t *a, uint16_t addr, uint8_t bit);
void    avr_io_set_bit(avr_t *a, uint16_t addr, uint8_t bit, bool value);

void avr_gpio_reset(avr_t *a);
bool avr_gpio_io_read(avr_t *a, uint16_t addr, uint8_t *out);
bool avr_gpio_io_write(avr_t *a, uint16_t addr, uint8_t value);

void avr_timer_reset(avr_t *a);
void avr_timer_tick(avr_t *a, uint8_t cycles);
bool avr_timer_io_read(avr_t *a, uint16_t addr, uint8_t *out);
bool avr_timer_io_write(avr_t *a, uint16_t addr, uint8_t value);

void avr_usart_reset(avr_t *a);
void avr_usart_tick(avr_t *a, uint8_t cycles);
bool avr_usart_io_read(avr_t *a, uint16_t addr, uint8_t *out);
bool avr_usart_io_write(avr_t *a, uint16_t addr, uint8_t value);

void avr_eeprom_reset(avr_t *a);
void avr_eeprom_tick(avr_t *a, uint8_t cycles);
bool avr_eeprom_io_write(avr_t *a, uint16_t addr, uint8_t value);

void avr_spi_reset(avr_t *a);
void avr_spi_tick(avr_t *a, uint8_t cycles);
bool avr_spi_io_read(avr_t *a, uint16_t addr, uint8_t *out);
bool avr_spi_io_write(avr_t *a, uint16_t addr, uint8_t value);

void avr_adc_reset(avr_t *a);
void avr_adc_tick(avr_t *a, uint8_t cycles);
bool avr_adc_io_read(avr_t *a, uint16_t addr, uint8_t *out);
bool avr_adc_io_write(avr_t *a, uint16_t addr, uint8_t value);

#endif /* AVRCORE_INTERNAL_H */

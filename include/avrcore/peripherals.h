/*
 * Peripheral clocking and the host-facing peripheral API.
 *
 * Everything on this chip runs off the same clock as the CPU (9), so there's
 * no separate timer clock to drift against the instruction stream. The
 * prescaler is literally a count of CPU cycles, and a /64 tick means "every
 * 64th cycle since it was last reset". The interpreter hands each
 * instruction's cost to avr_peripherals_tick and everything downstream counts
 * off that one number, which is why _delay_ms(1000) comes out at exactly one
 * simulated second.
 *
 * Ticking happens after the instruction takes effect, so starting a timer
 * doesn't also count as a tick of it.
 *
 * Most I/O registers are just bytes, and memory.c handles those. The ones
 * that actually do something on access get claimed by the io_read/io_write
 * hooks below, which return true if they handled the address.
 */
#ifndef AVRCORE_PERIPHERALS_H
#define AVRCORE_PERIPHERALS_H

#include "avrcore/avr.h"

#ifdef __cplusplus
extern "C" {
#endif

void avr_peripherals_tick(avr_t *avr, uint8_t cycles);
void avr_peripherals_reset(avr_t *avr);

/* Non-const because some reads have side effects: UDR0 pops the FIFO,
 * TCNT1L latches TCNT1H. */
bool avr_peripherals_io_read(avr_t *avr, uint16_t addr, uint8_t *out);
bool avr_peripherals_io_write(avr_t *avr, uint16_t addr, uint8_t value);

/*
 * Hold an input pin at a level, the way something wired to the board would.
 * Pass driven = false to let go, after which the pin reads back whatever the
 * internal pull-up says (14.2.1). Does nothing to a pin configured as an
 * output, since on real hardware that's a short, not an input.
 */
void avr_gpio_drive_pin(avr_t *avr, avr_port_id_t port, uint8_t pin, bool level, bool driven);

/* What PINx would report for this pin right now. */
bool avr_gpio_read_pin(const avr_t *avr, avr_port_id_t port, uint8_t pin);

/* Called on every PORTx or DDRx change. NULL to detach. */
void avr_gpio_on_write(avr_t *avr, avr_port_write_fn fn, void *ctx);

/* Called once per byte the USART finishes shifting out. NULL to detach. */
void avr_usart_on_tx(avr_t *avr, avr_usart_tx_fn fn, void *ctx);

/*
 * Hand a byte to the receiver, as whatever's on the other end of the wire
 * would. It takes a full frame time to arrive before RXC0 goes up. Returns
 * false if the receiver is off or still busy with the last byte.
 */
bool avr_usart_receive(avr_t *avr, uint8_t byte);

/* Cycles per frame at the current baud setting and frame format (20.3.1).
 * Zero if the baud generator isn't running. */
uint32_t avr_usart_frame_cycles(const avr_t *avr);

/* Bits in a frame: 1 start, 5-9 data, maybe parity, 1 or 2 stop. */
uint8_t avr_usart_frame_bits(const avr_t *avr);

/*
 * The device on the other end of the SPI bus. Called once per byte, when the
 * byte has finished shifting (8 SCK periods after the SPDR write), with the
 * byte the master sent; whatever it returns is what the master reads back
 * from SPDR. Chip select is a GPIO like any other: watch it with
 * avr_gpio_on_write. NULL to detach, after which MISO reads 0xFF.
 */
void avr_spi_on_transfer(avr_t *avr, avr_spi_xfer_fn fn, void *ctx);

/*
 * What the analog pins read. Called at the end of each conversion with the
 * channel from ADMUX (0-8; 14 and 15 are answered by the chip itself).
 * Return 0..1023; larger values are clamped. NULL to detach, after which
 * every pin reads 0.
 */
void avr_adc_on_sample(avr_t *avr, avr_adc_sample_fn fn, void *ctx);

/* Fire a Timer1 input capture, as the ICP1 pin would (16.6). */
void avr_timer1_capture(avr_t *avr);

/* Direct EEPROM access so a host can save and reload the array. The core
 * never touches a file, so this is the only way to persist one. */
avr_result_t avr_eeprom_read(const avr_t *avr, uint16_t addr, uint8_t *out);
avr_result_t avr_eeprom_write(avr_t *avr, uint16_t addr, uint8_t value);

#ifdef __cplusplus
}
#endif

#endif
